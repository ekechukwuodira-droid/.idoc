// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
// Line Breaker - layout engine support, not part of any container block.
// Pure logic over already-resolved formatting + a TextMetrics implementation;
// no I/O. Thread-safe as long as the TextMetrics/StyleResolver are (both
// shipped implementations are).
//
// WHAT IT DOES
//   * Greedy (first-fit, Word-compatible) line breaking driven by UAX #14
//     break opportunities computed over the WHOLE paragraph, so a word
//     formatted across several runs ("**Hel**lo"), a footnote marker glued to
//     its word, "1,000", "$5", URLs, CJK, ZWSP, NBSP and word-joiners all break
//     (or refuse to) exactly as they should.
//   * Whitespace is preserved exactly: multiple and leading spaces keep their
//     width. Trailing spaces at a wrap "hang" past the margin (they never
//     cause a wrap and never count toward alignment).
//   * Soft hyphens and (optionally) dictionary/pattern hyphenation through the
//     Hyphenator interface; a visible hyphen is inserted only when a line
//     actually ends there, and only if it fits.
//   * Words wider than a line are broken at grapheme boundaries instead of
//     overflowing (disable with LineBreakerOptions::break_long_words).
//   * Tabs: custom stops (any order), default stops, hanging-indent implicit
//     stop, left/center/right/decimal alignment, leaders, positions measured
//     from the margin (not from the indent), clamped to the right edge.
//   * Justification with exact per-space remainder distribution.
//   * Bidi (UAX #9 subset): per-atom embedding levels, visual order per line,
//     start/end alignment swap for RTL paragraphs.
//   * Vertical metrics from real ascent/descent/line-gap with baseline
//     alignment across mixed sizes, super/subscript scaling and shift, all
//     paragraph line rules, correct height for empty lines.
//   * Source offsets on every atom (and optionally per-cluster advances) so an
//     editor can map carets, selections and hit-tests back to the text.
//
// ASSUMPTION (indent interaction with first-line/hanging): the model carries
// `first_line` and `hanging` as independent twip fields. They combine as
// `first_line - hanging`, applied to the first line only; continuation lines
// use plain `left`.
//
// ASSUMPTION (superscript/subscript): the breaker scales script runs by
// LineBreakerOptions::script_size_scale and reports the effective size and
// baseline shift on each atom. If the style resolver already scales
// `size_pt` for script runs, set script_size_scale to 1.0.

#include "idoc/layout/text_metrics.hpp"
#include "idoc/model/paragraph.hpp"
#include "idoc/resolve/style_resolver.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace idoc::layout {

// One measured, positioned inline atom within a line. Kept flat so the
// paginator never needs to re-measure or re-resolve formatting once
// lines exist.
struct InlineAtom {
    std::string run_id;
    std::string hyperlink_id; // canonical hyperlink registry ID when this atom belongs to a link
    std::string text; // canonical source substring this atom covers
    std::string display_text; // exact Unicode case-transformed text used for measurement/rendering
    uint32_t width_twips = 0;
    bool is_note_marker = false;
    std::optional<model::NoteKind> note_kind; // set iff is_note_marker
    std::string note_id;                      // valid iff is_note_marker
    bool is_image = false;
    std::string image_resource_id;
    uint32_t image_width_twips = 0;
    uint32_t image_height_twips = 0;
    bool is_field_ref = false;
    std::string field_id; // valid iff is_field_ref
    bool is_tab = false;
    model::TabLeader tab_leader = model::TabLeader::kNone;
    model::TabAlignment tab_alignment = model::TabAlignment::kLeft;

    // ---- Additions (all default to "not set", so old aggregate use still works)
    uint32_t run_index = 0;      // index into Paragraph::runs
    uint32_t source_begin = 0;   // byte range in Run::text this atom covers
    uint32_t source_end = 0;     // (empty range for an inserted hyphen)
    bool is_space = false;       // a stretchable inter-word space
    bool is_line_break = false;  // a manual line break character (zero width)
    bool is_soft_hyphen = false; // U+00AD (zero width; see is_inserted_hyphen)
    bool is_inserted_hyphen = false; // visible "-" added because the line ends at a hyphenation point
    bool is_hanging = false;     // trailing space hanging past the margin
    uint8_t bidi_level = 0;
    // Resolved run presentation. Kept on the layout atom so rendering never
    // has to reopen the document model or re-run style inheritance.
    std::string font_family;
    std::string font_fallback;
    std::string language; // resolved BCP-47 language; renderer must not guess en-US
    model::Color foreground{};
    model::Color highlight{0, 0, 0, 0};   // transparent: no highlight
    uint8_t underline = model::underline_value::kNone;
    bool bold = false;
    bool italic = false;
    bool strikethrough = false;
    bool small_caps = false;
    bool all_caps = false;
    float character_spacing_pt = 0.0f;
    float effective_size_pt = 0; // size to draw at (script scaling applied)
    int32_t baseline_shift_twips = 0; // + raises (superscript), - lowers (subscript)
    int32_t x_twips = 0;         // start of the atom within the line (see LineBox)
    // Populated only with LineBreakerOptions::record_cluster_advances:
    std::vector<int32_t> cluster_advances;     // per grapheme, twips
    std::vector<uint32_t> cluster_source_ends; // per grapheme, byte offset in Run::text

    // Wave 20: populated only with LineBreakerOptions::record_glyph_runs.
    // Authoritative glyph geometry for renderer and hit-testing. When non-empty,
    // cluster_advances may still be filled from the same data for compatibility.
    std::vector<GlyphRun> glyph_runs;
    bool has_glyph_runs() const { return !glyph_runs.empty(); }
};

struct LineBox {
    std::string paragraph_id;
    std::vector<InlineAtom> atoms; // logical order
    uint32_t content_width_twips = 0; // sum of atom widths actually used by this line (excl. hanging spaces)
    uint32_t height_twips = 0;        // line height after the paragraph's line-spacing rule
    bool is_paragraph_start = false;  // first produced line of its paragraph
    bool is_paragraph_end = false;    // last produced line of its paragraph
    // Runtime positioning metadata consumed by a renderer. These are derived
    // from resolved paragraph formatting and are deliberately not persisted
    // in the document model.
    uint32_t leading_indent_twips = 0;       // alignment offset (right/center/RTL-start), excludes paragraph indent
    uint32_t justification_extra_twips = 0;  // total spare width to distribute over stretchable spaces
    uint32_t justification_space_count = 0;

    // ---- Additions
    uint32_t hanging_width_twips = 0;    // trailing spaces past the margin
    uint32_t line_start_offset_twips = 0; // paragraph indent of this line: left (+ first_line - hanging on line 1)
    uint32_t available_width_twips = 0;  // content width this line was broken against
    std::string list_label;              // first line of a list item: its label ("1.", "•"), drawn before the text
    uint32_t list_label_x = 0;           // where the label starts, from the line's origin (left indent minus the hang)
    uint32_t baseline_twips = 0;         // top of line -> baseline
    uint32_t descent_twips = 0;          // baseline -> bottom of line
    bool ends_with_forced_break = false;
    bool ends_with_hyphen = false;       // last atom is an inserted hyphen
    bool paragraph_rtl = false;
    // Visual left-to-right order of atoms (indices into `atoms`). Empty means
    // "identity" (pure LTR line).
    std::vector<uint32_t> visual_order;

    // Extra width to add to the k-th (0-based, logical order) stretchable
    // space. Distributes the remainder one twip at a time to the first spaces,
    // so the widths sum to exactly justification_extra_twips.
    uint32_t justification_extra_for_space(uint32_t k) const {
        if (justification_space_count == 0) return 0;
        const uint32_t base = justification_extra_twips / justification_space_count;
        const uint32_t rem = justification_extra_twips % justification_space_count;
        return base + (k < rem ? 1u : 0u);
    }

    // Final position of an atom: line_start_offset + leading_indent + atom.x_twips
    // (x_twips already includes justification and bidi visual order).
};

// Optional automatic hyphenation. Implementations return byte offsets INTO
// `word_utf8` (ascending, on grapheme boundaries) where a hyphen may be
// inserted. Must be thread-safe.
class Hyphenator {
public:
    virtual ~Hyphenator() = default;
    virtual std::vector<uint32_t> break_points(std::string_view word_utf8, std::string_view language) const = 0;
};

enum class BaseDirection : uint8_t { kAuto, kLtr, kRtl };

struct LineBreakerOptions {
    // Script (super/subscript) rendering.
    float script_size_scale = 2.0f / 3.0f;
    float superscript_raise_ratio = 0.33f; // of the base font size
    float subscript_lower_ratio = 0.14f;

    // Breaking.
    bool break_long_words = true;   // grapheme-level emergency break instead of overflowing
    bool enable_soft_hyphen = true;
    const Hyphenator* hyphenator = nullptr; // not owned; nullptr = no automatic hyphenation

    // ---- Language selection for hyphenation (per word). The language of a word
    // is the first non-empty of:
    //   1. language_resolver(paragraph, run_index)        (your callback)
    //   2. the run's `language` / `lang` member            (if the model has one)
    //   3. the paragraph's `language` / `lang` member      (if the model has one)
    //   4. `language` below                                (document default)
    // A word spanning runs takes the language of its first run. Pair this with a
    // HyphenationRegistry so each tag reaches the right hyphenator.
    std::string language;                   // default tag, e.g. "en-GB"
    std::function<std::string(const model::Paragraph&, uint32_t run_index)> language_resolver;
    // Opt-in: a word containing an Igbo-specific letter (ị ọ ụ ṅ, either case) is
    // hyphenated as `igbo_language_tag` whatever its run says. Words without those
    // letters (nne, nwa, ...) are ambiguous and keep the run's language.
    bool igbo_orthography_detection = false;
    std::string igbo_language_tag = "ig";

    uint32_t hyphenation_min_word_length = 5; // in graphemes
    uint32_t hyphenation_min_prefix = 2;
    uint32_t hyphenation_min_suffix = 2;
    uint32_t min_line_width_twips = 100;    // floor for degenerate column widths
    uint32_t default_tab_twips = 720;       // 0.5 inch

    // Justification.
    bool justify_lines_ending_in_break = false; // Word leaves manual-break lines ragged

    // Direction.
    BaseDirection base_direction = BaseDirection::kAuto;
    bool rtl_swaps_alignment = true; // left/right mean start/end in RTL paragraphs

    // Editor support.
    bool record_cluster_advances = false;

    // Wave 20: capture full GlyphRun data on each InlineAtom.
    // Independent of record_cluster_advances; when true the breaker also
    // fills cluster_advances from the glyph data if the latter flag is set.
    bool record_glyph_runs = false;
};

// Track 2 / 2.2 — optional per-line width constraint (e.g. float exclusions).
// y_offset_twips is the distance from the first line's top to this line's top
// within the paragraph flow. estimated_height_twips is a hint for the band
// height used when querying exclusion geometry (often the previous line height
// or a default). Return value is the max content width for that line before
// paragraph indent is applied (same meaning as available_width_twips).
using LineWidthFn = std::function<uint32_t(bool first_line,
                                           uint32_t y_offset_twips,
                                           uint32_t estimated_height_twips)>;
// Optional per-line left-edge offset (e.g. when a float sits on the left side of the column).
using LineOffsetFn = std::function<int32_t(bool first_line,
                                           uint32_t y_offset_twips,
                                           uint32_t estimated_height_twips)>;

class LineBreaker {
public:
    explicit LineBreaker(const TextMetrics& metrics, LineBreakerOptions options = {})
        : metrics_(metrics), options_(std::move(options)) {}

    // `available_width_twips` is the content width of the column/cell
    // this paragraph flows into, before any paragraph-level indent is
    // applied -- indent is applied per-line internally.
    // When `dynamic_width` is set, each line's base width is
    // min(available_width_twips, dynamic_width(...)).
    // When `dynamic_offset` is set, its return value is added to each line's
    // line_start_offset_twips (shifting text clear of left-side exclusions).
    std::vector<LineBox> break_paragraph(const model::Paragraph& paragraph,
                                          const resolve::ResolvedParagraphFormat& para_format,
                                          const resolve::StyleResolver& resolver,
                                          uint32_t available_width_twips,
                                          const LineWidthFn* dynamic_width = nullptr,
                                          const LineOffsetFn* dynamic_offset = nullptr) const;

    const LineBreakerOptions& options() const { return options_; }

private:
    const TextMetrics& metrics_;
    LineBreakerOptions options_;
};

} // namespace idoc::layout
