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

std::size_t utf8_codepoint_count(const std::string& utf8_text) { return uni::decode_utf8(utf8_text).size(); }

// ===========================================================================
// TextMetrics defaults (derived from the legacy single-string API)
// ===========================================================================
ShapedRun TextMetrics::shape_run(const std::string& utf8_text, const model::FontRef& font,
                                 const TextStyle& style) const {
    ShapedRun run;
    int32_t total = 0;
    for (const auto& g : uni::split_graphemes(utf8_text)) {
        const std::string piece = utf8_text.substr(g.begin, g.end - g.begin);
        ShapedCluster c;
        c.byte_begin = g.begin;
        c.byte_end = g.end;
        c.advance_twips = static_cast<int32_t>(formatted_text_width_twips(
            piece, font, style.size_pt, style.bold, style.italic, style.character_spacing_pt,
            style.small_caps, style.all_caps));
        total += c.advance_twips;
        run.clusters.push_back(c);
    }
    run.width_twips = total;
    return run;
}

FontVerticalMetrics TextMetrics::font_vertical_metrics(const model::FontRef& font, float size_pt,
                                                       bool bold, bool italic) const {
    (void)bold;
    (void)italic;
    const int32_t h = std::max<int32_t>(1, static_cast<int32_t>(line_height_twips(font, size_pt)));
    FontVerticalMetrics m;
    m.ascent_twips = static_cast<int32_t>(std::lround(h * 0.8));
    m.descent_twips = h - m.ascent_twips;
    m.line_gap_twips = 0;
    return m;
}

// StubTextMetrics (legacy, deterministic)
// ===========================================================================
uint32_t StubTextMetrics::text_width_twips(const std::string& utf8_text, const model::FontRef& font, float size_pt,
                                           bool bold) const {
    (void)font;
    float advance = static_cast<float>(utf8_codepoint_count(utf8_text)) * size_pt * kAverageAdvanceRatio;
    if (bold) advance *= kBoldWidthFactor;
    return static_cast<uint32_t>(std::lround(advance * 20.0f));
}

uint32_t StubTextMetrics::line_height_twips(const model::FontRef& font, float size_pt) const {
    (void)font;
    return static_cast<uint32_t>(std::lround(size_pt * kLineHeightRatio * 20.0f));
}


} // namespace idoc::layout
