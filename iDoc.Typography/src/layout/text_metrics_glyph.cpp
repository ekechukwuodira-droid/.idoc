// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "text_metrics_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace idoc::layout {
using namespace detail;
namespace uni = unicode;

// ===========================================================================
// Wave 20 — GlyphShapedRun helpers + default shape_glyph_run
// ===========================================================================

bool GlyphShapedRun::validate(std::string* diagnostic) const {
    int32_t sum = 0;
    for (const auto& run : runs) {
        if (run.cluster_map.empty()) {
            if (diagnostic) *diagnostic = "GlyphRun has empty cluster_map";
            return false;
        }
        if (run.cluster_map.back() != static_cast<uint32_t>(run.glyphs.size())) {
            if (diagnostic) *diagnostic = "GlyphRun cluster_map sentinel != glyph count";
            return false;
        }
        for (std::size_t i = 1; i < run.cluster_map.size(); ++i) {
            if (run.cluster_map[i] < run.cluster_map[i - 1]) {
                if (diagnostic) *diagnostic = "GlyphRun cluster_map not monotonic";
                return false;
            }
        }
        for (const auto& g : run.glyphs) {
            if (g.advance_twips < 0) {
                if (diagnostic) *diagnostic = "negative glyph advance";
                return false;
            }
            sum += g.advance_twips;
        }
    }
    if (sum != width_twips) {
        if (diagnostic) *diagnostic = "GlyphShapedRun width_twips != sum of glyph advances";
        return false;
    }
    return true;
}



uint16_t probe_script_id(const std::string& utf8) {
    // Lightweight script probe for cache/diagnostics (not a full UAX #24 engine).
    // Returns a stable non-zero id when a non-Latin script is detected.
    for (unsigned char c : utf8) {
        if (c < 0x80) continue;
        // Decode roughly via lead byte ranges.
        break;
    }
    const auto cps = uni::decode_utf8(utf8);
    for (char32_t cp : cps) {
        if (cp >= 0x0600 && cp <= 0x06FF) return 1;   // Arabic
        if (cp >= 0x0590 && cp <= 0x05FF) return 2;   // Hebrew
        if (cp >= 0x0900 && cp <= 0x097F) return 3;   // Devanagari
        if (cp >= 0x0E00 && cp <= 0x0E7F) return 4;   // Thai
        if (cp >= 0x3040 && cp <= 0x30FF) return 5;   // Hiragana/Katakana
        if (cp >= 0x4E00 && cp <= 0x9FFF) return 6;   // CJK Unified
        if (cp >= 0xAC00 && cp <= 0xD7AF) return 7;   // Hangul
        if (cp >= 0x0400 && cp <= 0x04FF) return 8;   // Cyrillic
        if (cp >= 0x0370 && cp <= 0x03FF) return 9;   // Greek
    }
    return 0; // Latin / unknown
}

void derive_clusters_from_glyph_runs(const std::vector<GlyphRun>& runs,
                                     uint32_t atom_source_begin,
                                     uint32_t atom_source_end,
                                     std::vector<int32_t>& advances_out,
                                     std::vector<uint32_t>& ends_out) {
    advances_out.clear();
    ends_out.clear();
    if (runs.empty()) return;

    for (const auto& gr : runs) {
        if (gr.glyphs.empty()) continue;
        // Prefer explicit cluster_map when it describes more than identity.
        if (gr.cluster_map.size() >= 2) {
            for (std::size_t ci = 0; ci + 1 < gr.cluster_map.size(); ++ci) {
                const uint32_t g0 = gr.cluster_map[ci];
                const uint32_t g1 = gr.cluster_map[ci + 1];
                if (g1 < g0 || g1 > gr.glyphs.size()) continue;
                int32_t adv = 0;
                for (uint16_t gi = g0; gi < g1; ++gi) adv += gr.glyphs[gi].advance_twips;
                advances_out.push_back(adv);
            }
        } else {
            for (const auto& g : gr.glyphs) advances_out.push_back(g.advance_twips);
        }
    }
    if (advances_out.empty()) return;

    // Map clusters onto [atom_source_begin, atom_source_end].
    // Prefer glyph-run source range when it looks valid; else distribute evenly.
    uint32_t range_begin = atom_source_begin;
    uint32_t range_end = atom_source_end;
    if (!runs.empty() && runs.front().source_end > runs.front().source_begin) {
        range_begin = runs.front().source_begin;
        range_end = runs.back().source_end;
        if (range_end < range_begin) {
            range_begin = atom_source_begin;
            range_end = atom_source_end;
        }
    }
    const std::size_t n = advances_out.size();
    ends_out.resize(n);
    if (range_end <= range_begin) {
        for (std::size_t i = 0; i < n; ++i) ends_out[i] = atom_source_begin;
        return;
    }
    for (std::size_t i = 0; i < n; ++i) {
        // Inclusive end of cluster i in source bytes (exclusive end marker).
        ends_out[i] = range_begin + static_cast<uint32_t>(((i + 1) * (range_end - range_begin) + n - 1) / n);
    }
    ends_out.back() = range_end;
}

uint32_t hit_test_clusters(int32_t local_x,
                           uint8_t bidi_level,
                           uint32_t source_begin,
                           const std::vector<int32_t>& advances,
                           const std::vector<uint32_t>& ends,
                           bool* trailing) {
    if (trailing) *trailing = false;
    if (advances.empty() || advances.size() != ends.size()) return source_begin;
    const bool rtl = (bidi_level & 1u) != 0;
    if (local_x <= 0) {
        if (rtl) {
            if (trailing) *trailing = true;
            return ends.back();
        }
        return source_begin;
    }
    const int32_t rel = local_x;
    int32_t acc = 0;
    for (std::size_t vi = 0; vi < advances.size(); ++vi) {
        const std::size_t logical = rtl ? (advances.size() - 1 - vi) : vi;
        const int32_t w = std::max(0, advances[logical]);
        const uint32_t begin = logical ? ends[logical - 1] : source_begin;
        const uint32_t end = ends[logical];
        if (rel <= acc + w / 2) {
            if (rtl) {
                if (trailing) *trailing = true;
                return end;
            }
            if (trailing) *trailing = false;
            return begin;
        }
        if (rel <= acc + w) {
            if (rtl) {
                if (trailing) *trailing = false;
                return begin;
            }
            if (trailing) *trailing = true;
            return end;
        }
        acc += w;
    }
    if (rtl) {
        if (trailing) *trailing = false;
        return source_begin;
    }
    if (trailing) *trailing = true;
    return ends.back();
}

int32_t caret_x_from_clusters(uint32_t source_offset,
                              uint8_t bidi_level,
                              uint32_t source_begin,
                              const std::vector<int32_t>& advances,
                              const std::vector<uint32_t>& ends) {
    if (advances.empty() || advances.size() != ends.size()) return 0;
    const bool rtl = (bidi_level & 1u) != 0;
    if (rtl) {
        int32_t total = 0;
        for (int32_t a : advances) total += std::max(0, a);
        int32_t x = total;
        for (std::size_t li = 0; li < advances.size(); ++li) {
            const uint32_t begin = li ? ends[li - 1] : source_begin;
            const uint32_t end = ends[li];
            const int32_t w = std::max(0, advances[li]);
            if (source_offset <= begin) return x;
            if (source_offset < end) return x;
            x -= w;
        }
        return 0;
    }
    int32_t x = 0;
    for (std::size_t li = 0; li < advances.size(); ++li) {
        const uint32_t begin = li ? ends[li - 1] : source_begin;
        const uint32_t end = ends[li];
        const int32_t w = std::max(0, advances[li]);
        if (source_offset <= begin) return x;
        if (source_offset < end) {
            // Place caret at start of this cluster (conservative).
            return x;
        }
        x += w;
    }
    return x;
}

GlyphShapedRun TextMetrics::shape_glyph_run(const std::string& utf8_text,
                                            const std::string& source_utf8,
                                            const model::FontRef& font,
                                            const TextStyle& style,
                                            const std::string& locale,
                                            uint8_t bidi_level) const {
    // Default: synthesize one GlyphRun from grapheme-level shape_run so
    // non-platform builds and unit tests remain functional.
    (void)locale;
    const std::string& src = source_utf8.empty() ? utf8_text : source_utf8;
    ShapedRun shaped = shape_run(utf8_text, font, style);

    GlyphRun gr;
    gr.face.family = font.family.empty() ? std::string("serif") : font.family;
    gr.face.size_pt = style.size_pt;
    gr.face.weight = style.bold ? 700 : 400;
    gr.face.style = style.italic ? 1 : 0;
    gr.face.locale = locale.empty() ? "en-US" : locale;
    gr.bidi_level = bidi_level;
    gr.is_rtl = (bidi_level % 2) == 1;
    gr.source_begin = 0;
    gr.source_end = static_cast<uint32_t>(src.size());
    gr.display_begin = 0;
    gr.display_end = static_cast<uint32_t>(utf8_text.size());

    gr.cluster_map.reserve(shaped.clusters.size() + 1);
    gr.glyphs.reserve(shaped.clusters.size());
    for (const auto& c : shaped.clusters) {
        gr.cluster_map.push_back(static_cast<uint32_t>(gr.glyphs.size()));
        Glyph g;
        g.glyph_id = 0;  // unknown in portable path
        g.advance_twips = c.advance_twips;
        gr.glyphs.push_back(g);
    }
    gr.cluster_map.push_back(static_cast<uint32_t>(gr.glyphs.size()));
    if (style.kern) gr.features.push_back({ot_tag('k','e','r','n'), 1});
    if (style.liga) gr.features.push_back({ot_tag('l','i','g','a'), 1});
    if (style.clig) gr.features.push_back({ot_tag('c','l','i','g'), 1});
    if (style.calt) gr.features.push_back({ot_tag('c','a','l','t'), 1});
    gr.script = probe_script_id(utf8_text);
    gr.bidi_level = bidi_level;
    gr.is_rtl = (bidi_level % 2) == 1;

    GlyphShapedRun out;
    out.width_twips = shaped.width_twips;
    out.runs.push_back(std::move(gr));
    return out;
}


} // namespace idoc::layout
