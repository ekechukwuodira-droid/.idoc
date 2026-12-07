// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
// Typography metrics for the layout engine.
//
// TextMetrics is the seam between the layout engine and the platform text
// stack. The engine asks for exactly two things:
//
//   1. shape_run()             - per-grapheme advances of a run of text, in
//                                twips, with kerning/ligatures/fallback fonts
//                                already applied by the platform.
//   2. shape_glyph_run()       - full glyph runs (IDs, advances, offsets,
//                                cluster map, font-face identity, script).
//                                Wave 20 authoritative shaping seam.
//   3. font_vertical_metrics() - ascent / descent / line gap of a font.
//
// Where a line may break, hyphenation, bidi order, tabs and justification are
// NOT platform concerns: they live in the breaker and unicode_text so layout is
// identical on every OS. Only measurement differs.
//
// Implementations:
//   * WordTextMetrics  - production. DirectWrite on Windows (system font
//                        collection, family fallback chain, kerning,
//                        ligatures, per-cluster advances); a deterministic
//                        proportional model elsewhere. Thread-safe; results
//                        are cached (safe to share with the background
//                        pagination thread).
//   * StubTextMetrics  - legacy fixed-ratio model kept for unit tests.
//
// The pre-existing single-string API (text_width_twips, line_height_twips,
// formatted_text_width_twips) is unchanged, so existing subclasses keep
// working: the default shape_run()/font_vertical_metrics() are derived from
// them.

#include "idoc/model/theme.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace idoc::layout {

// Word renders small capitals as capitals at roughly 80% of the point size.
inline constexpr float kSmallCapsScale = 0.8f;

struct TextStyle {
    float size_pt = 11.0f;
    bool bold = false;
    bool italic = false;
    float character_spacing_pt = 0.0f; // added after every grapheme (Word semantics)
    bool small_caps = false;
    bool all_caps = false;
    // Wave 20 / 1.7 — OpenType feature toggles (applied at shaping time).
    bool liga = true;   // standard ligatures
    bool calt = true;   // contextual alternates
    bool kern = true;   // kerning
    bool clig = true;   // contextual ligatures
};

// Four-character OpenType feature tag (e.g. 'liga' = 0x6167696C little-endian pack).
struct OpenTypeFeature {
    uint32_t tag = 0;
    uint32_t value = 1;
    bool operator==(const OpenTypeFeature& o) const { return tag == o.tag && value == o.value; }
};

inline constexpr uint32_t ot_tag(char a, char b, char c, char d) {
    return (uint32_t(uint8_t(a))) | (uint32_t(uint8_t(b)) << 8) |
           (uint32_t(uint8_t(c)) << 16) | (uint32_t(uint8_t(d)) << 24);
}


// One user-perceived character (grapheme cluster) of the shaped text.
struct ShapedCluster {
    uint32_t byte_begin = 0; // byte range in the UTF-8 input
    uint32_t byte_end = 0;
    int32_t advance_twips = 0;
};

struct ShapedRun {
    std::vector<ShapedCluster> clusters;
    int32_t width_twips = 0; // == sum of advances (rounding is cumulative, never drifts)
};

// ---------------------------------------------------------------------------
// Wave 20 — glyph-level shaping (authoritative for renderer / hit-test)
// ---------------------------------------------------------------------------

// Stable identity of a font face used for a glyph run. Serializable cache key.
struct FontFaceKey {
    std::string family;          // requested family
    std::string face_name;       // actual face after fallback (may differ)
    uint16_t weight = 400;
    uint8_t  style  = 0;         // 0=normal, 1=italic, 2=oblique
    uint8_t  stretch = 5;        // DWRITE_FONT_STRETCH_NORMAL == 5
    float    size_pt = 11.0f;
    std::string locale;          // BCP-47 used for shaping
    uint32_t face_index = 0;
    uint64_t face_hash  = 0;     // implementation-defined stable hash

    bool operator==(const FontFaceKey& o) const {
        return family == o.family && face_name == o.face_name && weight == o.weight &&
               style == o.style && stretch == o.stretch && size_pt == o.size_pt &&
               locale == o.locale && face_index == o.face_index && face_hash == o.face_hash;
    }
};

struct Glyph {
    uint16_t glyph_id = 0;
    int32_t  advance_twips = 0;
    int32_t  offset_x_twips = 0;
    int32_t  offset_y_twips = 0;
};

// cluster_map[i] = first glyph index belonging to source cluster i.
// Length = source_cluster_count + 1 (sentinel = glyph count).
struct GlyphRun {
    FontFaceKey face;
    uint8_t     bidi_level = 0;
    uint16_t    script    = 0;   // platform script id when known (e.g. DWRITE script)
    bool        is_rtl    = false;
    bool        is_sideways = false;

    uint32_t source_begin = 0;   // byte range in original UTF-8 source
    uint32_t source_end   = 0;
    uint32_t display_begin = 0;  // range in the (case-mapped) string that was shaped
    uint32_t display_end   = 0;

    // Features actually requested for this run (for cache identity / diagnostics).
    std::vector<OpenTypeFeature> features;

    std::vector<Glyph>    glyphs;
    std::vector<uint32_t> cluster_map;

    int32_t width_twips() const {
        int32_t w = 0;
        for (const auto& g : glyphs) w += g.advance_twips;
        return w;
    }
    bool empty() const { return glyphs.empty(); }
};

struct GlyphShapedRun {
    std::vector<GlyphRun> runs;
    int32_t width_twips = 0;  // sum of run widths

    // Validate invariants; returns false and fills diagnostic on failure.
    bool validate(std::string* diagnostic = nullptr) const;
};

// Wave 20 / 1.6 — shared cluster map for hit-test and caret.
// Prefer glyph-run geometry when present; otherwise leave outs unchanged.
void derive_clusters_from_glyph_runs(const std::vector<GlyphRun>& runs,
                                     uint32_t atom_source_begin,
                                     uint32_t atom_source_end,
                                     std::vector<int32_t>& advances_out,
                                     std::vector<uint32_t>& ends_out);

// local_x is relative to the atom's left edge (twips). Returns source byte
// offset into the original run text (absolute, using ends values).
uint32_t hit_test_clusters(int32_t local_x,
                           uint8_t bidi_level,
                           uint32_t source_begin,
                           const std::vector<int32_t>& advances,
                           const std::vector<uint32_t>& ends,
                           bool* trailing = nullptr);

// source_offset is an absolute byte offset; returns x relative to atom left.
// Best-effort script id from sample UTF-8 (0 = unknown / Latin default).
uint16_t probe_script_id(const std::string& utf8);

int32_t caret_x_from_clusters(uint32_t source_offset,
                              uint8_t bidi_level,
                              uint32_t source_begin,
                              const std::vector<int32_t>& advances,
                              const std::vector<uint32_t>& ends);


struct FontVerticalMetrics {
    int32_t ascent_twips = 0;
    int32_t descent_twips = 0;
    int32_t line_gap_twips = 0;
    int32_t height_twips() const { return ascent_twips + descent_twips + line_gap_twips; }
};

class TextMetrics {
public:
    virtual ~TextMetrics() = default;

    // ---- Legacy single-string API (source compatible) ----------------------
    virtual uint32_t text_width_twips(const std::string& utf8_text, const model::FontRef& font,
                                       float size_pt, bool bold) const = 0;

    virtual uint32_t line_height_twips(const model::FontRef& font, float size_pt) const = 0;

    virtual uint32_t formatted_text_width_twips(const std::string& utf8_text,
                                                const model::FontRef& font,
                                                float size_pt,
                                                bool bold,
                                                bool italic,
                                                float character_spacing_pt,
                                                bool small_caps,
                                                bool all_caps) const {
        (void)italic;
        (void)character_spacing_pt;
        (void)small_caps;
        (void)all_caps;
        return text_width_twips(utf8_text, font, size_pt, bold);
    }

    // ---- Shaping seam -------------------------------------------------------
    // Default: splits into graphemes and measures each with
    // formatted_text_width_twips() (no kerning). Platform backends override.
    virtual ShapedRun shape_run(const std::string& utf8_text, const model::FontRef& font,
                                const TextStyle& style) const;

    // Wave 20: full glyph runs. Default synthesizes trivial GlyphRuns from
    // shape_run() (one glyph per cluster, glyph_id=0) so non-Windows builds
    // and unit tests keep working. Platform backends override with real data.
    // `utf8_text` is normally the display (case-mapped) string; `source_utf8`
    // is the original source used for cluster mapping. When source is empty,
    // source ranges are taken as identity over utf8_text.
    virtual GlyphShapedRun shape_glyph_run(const std::string& utf8_text,
                                           const std::string& source_utf8,
                                           const model::FontRef& font,
                                           const TextStyle& style,
                                           const std::string& locale,
                                           uint8_t bidi_level = 0) const;

    // Default: derived from line_height_twips() (80% ascent / 20% descent).
    virtual FontVerticalMetrics font_vertical_metrics(const model::FontRef& font, float size_pt,
                                                      bool bold, bool italic) const;
};

// Production typography backend (see file comment).
class WordTextMetrics final : public TextMetrics {
public:
    explicit WordTextMetrics(std::string locale_name = "en-US");
    ~WordTextMetrics() override;

    WordTextMetrics(const WordTextMetrics&) = delete;
    WordTextMetrics& operator=(const WordTextMetrics&) = delete;

    uint32_t text_width_twips(const std::string& utf8_text, const model::FontRef& font,
                              float size_pt, bool bold) const override;
    uint32_t line_height_twips(const model::FontRef& font, float size_pt) const override;
    uint32_t formatted_text_width_twips(const std::string& utf8_text,
                                         const model::FontRef& font,
                                         float size_pt,
                                         bool bold,
                                         bool italic,
                                         float character_spacing_pt,
                                         bool small_caps,
                                         bool all_caps) const override;

    ShapedRun shape_run(const std::string& utf8_text, const model::FontRef& font,
                        const TextStyle& style) const override;
    GlyphShapedRun shape_glyph_run(const std::string& utf8_text,
                                   const std::string& source_utf8,
                                   const model::FontRef& font,
                                   const TextStyle& style,
                                   const std::string& locale,
                                   uint8_t bidi_level = 0) const override;
    FontVerticalMetrics font_vertical_metrics(const model::FontRef& font, float size_pt,
                                              bool bold, bool italic) const override;

    // True when a real shaping/font-metrics backend is active (DirectWrite
    // initialised). Diagnostics/tests only; layout semantics do not depend on it.
    bool has_real_typography_backend() const noexcept;

    // Drops cached shaping results (call after installing/removing fonts).
    void clear_caches() const;

    struct CacheStats {
        std::size_t shape_entries = 0;
        std::size_t shape_hits = 0;
        std::size_t shape_misses = 0;
    };
    CacheStats cache_stats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Legacy dependency-free metrics retained for deterministic unit tests.
class StubTextMetrics : public TextMetrics {
public:
    uint32_t text_width_twips(const std::string& utf8_text, const model::FontRef& font,
                              float size_pt, bool bold) const override;
    uint32_t line_height_twips(const model::FontRef& font, float size_pt) const override;

private:
    static constexpr float kAverageAdvanceRatio = 0.52f;
    static constexpr float kBoldWidthFactor = 1.04f;
    static constexpr float kLineHeightRatio = 1.2f;
};

std::size_t utf8_codepoint_count(const std::string& utf8_text);

} // namespace idoc::layout
