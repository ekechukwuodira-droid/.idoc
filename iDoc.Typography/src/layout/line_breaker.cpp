// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/layout/line_breaker.hpp"

#include "idoc/layout/unicode_text.hpp"
#include "language_probe.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <type_traits>

namespace idoc::layout {
namespace {

namespace uni = unicode;

// ---------------------------------------------------------------------------
// Enum probes: the model enums may not expose every enumerator; missing ones
// simply compare false (so e.g. a model without kDecimal degrades to left).
// ---------------------------------------------------------------------------
#define IDOC_ENUM_PROBE(NAME)                                                              \
    template <class E, class = void> struct has_##NAME : std::false_type {};              \
    template <class E> struct has_##NAME<E, std::void_t<decltype(E::NAME)>> : std::true_type {}; \
    template <class E> bool is_##NAME(E v) {                                               \
        if constexpr (has_##NAME<E>::value) return v == E::NAME;                           \
        else { (void)v; return false; }                                                    \
    }
IDOC_ENUM_PROBE(kRight)
IDOC_ENUM_PROBE(kCenter)
IDOC_ENUM_PROBE(kDecimal)
IDOC_ENUM_PROBE(kSubscript)
#undef IDOC_ENUM_PROBE

// ---------------------------------------------------------------------------
// Data
// ---------------------------------------------------------------------------
enum class Kind : uint8_t { kGlyph, kTab, kBreak, kObject };

struct Item {
    Kind kind = Kind::kGlyph;
    uint32_t run = 0;
    uint32_t src_begin = 0;
    uint32_t src_end = 0;
    int32_t width = 0;
    char32_t cp = 0;          // base code point (U+FFFC for objects)
    bool space = false;       // stretchable/hanging breaking space
    bool shy = false;         // U+00AD
    bool zero_text = false;   // zero-width control (shy, ZWSP, BOM, WJ): atom text is empty
    bool hyphen_after = false; // hyphenator point: may break after this item with a visible hyphen
    uint8_t level = 0;
    int32_t ascent = 0;
    int32_t descent = 0;
    int32_t gap = 0;
    model::TabAlignment tab_align = model::TabAlignment::kLeft;
    model::TabLeader tab_leader = model::TabLeader::kNone;
};

struct RunInfo {
    resolve::ResolvedRunFormat fmt;
    TextStyle style;           // effective style used for shaping (script size applied)
    int32_t shift = 0;         // baseline shift, + up
    int32_t ascent = 0;
    int32_t descent = 0;
    int32_t gap = 0;
    int32_t hyphen_width = -1; // lazily measured
    std::string language; // resolved BCP-47 language for shaping/rendering
};

struct TabStop {
    int64_t pos = 0;
    model::TabAlignment align = model::TabAlignment::kLeft;
    model::TabLeader leader = model::TabLeader::kNone;
    bool implicit_first_line_only = false;
};

int32_t lround32(double v) { return static_cast<int32_t>(std::lround(v)); }

} // namespace

std::vector<LineBox> LineBreaker::break_paragraph(const model::Paragraph& paragraph,
                                                   const resolve::ResolvedParagraphFormat& para_format,
                                                   const resolve::StyleResolver& resolver,
                                                   uint32_t available_width_twips,
                                                   const LineWidthFn* dynamic_width,
                                                   const LineOffsetFn* dynamic_offset) const {
    const LineBreakerOptions& opts = options_;
    const TextMetrics& metrics = metrics_;

    // ------------------------------------------------------------------
    // 1. Resolve formatting once per run.
    // ------------------------------------------------------------------
    auto make_info = [&](const resolve::ResolvedRunFormat& fmt) {
        RunInfo info;
        info.fmt = fmt;
        const bool script = fmt.vertical_align != model::TextVerticalAlign::kBaseline;
        const bool sub = script && is_kSubscript(fmt.vertical_align);
        info.style.size_pt = script ? fmt.size_pt * opts.script_size_scale : fmt.size_pt;
        info.style.bold = fmt.bold;
        info.style.italic = fmt.italic;
        info.style.character_spacing_pt = fmt.character_spacing_pt;
        info.style.small_caps = fmt.small_caps;
        info.style.all_caps = fmt.all_caps;
        const FontVerticalMetrics vm =
            metrics.font_vertical_metrics(fmt.font, info.style.size_pt, fmt.bold, fmt.italic);
        if (!script) {
            info.ascent = vm.ascent_twips;
            info.descent = vm.descent_twips;
            info.gap = vm.line_gap_twips;
        } else if (!sub) {
            info.shift = lround32(fmt.size_pt * 20.0 * opts.superscript_raise_ratio);
            info.ascent = vm.ascent_twips + info.shift;
            info.descent = std::max(0, vm.descent_twips - info.shift);
        } else {
            info.shift = -lround32(fmt.size_pt * 20.0 * opts.subscript_lower_ratio);
            info.ascent = std::max(0, vm.ascent_twips + info.shift);
            info.descent = vm.descent_twips - info.shift;
        }
        return info;
    };

    const RunInfo default_info = make_info(resolver.resolve_run(paragraph.style_id, std::nullopt));
    std::vector<RunInfo> infos;
    infos.reserve(paragraph.runs.size());
    const std::string paragraph_language(detail::language_hint(paragraph));
    for (uint32_t ri = 0; ri < paragraph.runs.size(); ++ri) {
        infos.push_back(make_info(resolver.resolve_run(paragraph, paragraph.runs[ri])));
        std::string lang;
        if (opts.language_resolver) lang = opts.language_resolver(paragraph, ri);
        if (lang.empty()) lang = std::string(detail::language_hint(paragraph.runs[ri]));
        if (lang.empty()) lang = paragraph_language;
        if (lang.empty()) lang = opts.language;
        infos.back().language = std::move(lang);
    }

    auto render_text = [&](std::string_view source, const TextStyle& style) {
        if (!style.all_caps && !style.small_caps) return std::string(source);
        std::string out;
        for (const auto& g : unicode::split_graphemes(source)) {
            const auto cps = unicode::decode_utf8(source.substr(g.begin, g.end-g.begin));
            for (const auto cp : cps) { const auto upper=unicode::to_upper_full(cp); for (const auto u : upper) unicode::append_utf8(out,u); }
        }
        return out;
    };

    auto apply_render_style = [&](InlineAtom& a, const RunInfo& info) {
        a.font_family = info.fmt.font.family;
        a.language = info.language;
        a.font_fallback = info.fmt.font.fallback.value_or("");
        a.foreground = info.fmt.color;
        a.highlight = info.fmt.highlight;
        a.bold = info.fmt.bold;
        a.italic = info.fmt.italic;
        a.underline = info.fmt.underline ? model::underline_value::kSingle : model::underline_value::kNone;
        a.strikethrough = info.fmt.strikethrough;
        a.small_caps = info.fmt.small_caps;
        a.all_caps = info.fmt.all_caps;
        a.character_spacing_pt = info.fmt.character_spacing_pt;
        a.effective_size_pt = info.style.size_pt;
    };

    auto hyphen_width = [&](uint32_t run_index) -> int32_t {
        RunInfo& info = infos[run_index];
        if (info.hyphen_width < 0)
            info.hyphen_width = metrics.shape_run("-", info.fmt.font, info.style).width_twips;
        return info.hyphen_width;
    };

    // ------------------------------------------------------------------
    // 2. Flatten the paragraph into items (one per grapheme / tab / break /
    //    inline object), keeping source offsets.
    // ------------------------------------------------------------------
    std::vector<Item> items;

    auto stamp_vertical = [&](Item& it, const RunInfo& info) {
        it.ascent = info.ascent;
        it.descent = info.descent;
        it.gap = info.gap;
    };

    auto add_text_segment = [&](uint32_t r, const std::string& text, std::size_t begin, std::size_t end) {
        const RunInfo& info = infos[r];
        const std::string seg = text.substr(begin, end - begin);
        const ShapedRun shaped = metrics.shape_run(seg, info.fmt.font, info.style);
        for (const ShapedCluster& c : shaped.clusters) {
            Item it;
            it.kind = Kind::kGlyph;
            it.run = r;
            it.src_begin = static_cast<uint32_t>(begin) + c.byte_begin;
            it.src_end = static_cast<uint32_t>(begin) + c.byte_end;
            it.width = std::max<int32_t>(0, c.advance_twips);
            std::size_t at = c.byte_begin;
            it.cp = uni::decode_next(seg, at);
            it.space = uni::is_breaking_space(it.cp);
            if (it.cp == 0xAD) it.shy = true;
            if (it.cp == 0xAD || it.cp == 0x200B || it.cp == 0xFEFF || it.cp == 0x2060) {
                it.zero_text = true;
                it.width = 0;
            }
            stamp_vertical(it, info);
            items.push_back(std::move(it));
        }
    };

    for (uint32_t r = 0; r < paragraph.runs.size(); ++r) {
        const auto& run = paragraph.runs[r];
        const RunInfo& info = infos[r];
        const int32_t natural_height = info.ascent + info.descent + info.gap;

        if (run.image_resource_id.has_value()) {
            Item it;
            it.kind = Kind::kObject;
            it.run = r;
            it.cp = 0xFFFC;
            const int32_t fallback_w = metrics.shape_run("[image]", info.fmt.font, info.style).width_twips;
            const int32_t w = run.image_width_twips.has_value() ? static_cast<int32_t>(*run.image_width_twips) : fallback_w;
            const int32_t h = run.image_height_twips.has_value() ? static_cast<int32_t>(*run.image_height_twips) : natural_height;
            it.width = w;
            it.src_begin = 0;
            it.src_end = static_cast<uint32_t>(run.text.size());
            it.ascent = std::max(h, info.ascent);
            it.descent = info.descent;
            it.gap = 0;
            items.push_back(std::move(it));
            continue;
        }

        if (run.field_ref.has_value() || run.note_ref.has_value()) {
            Item it;
            it.kind = Kind::kObject;
            it.run = r;
            it.cp = 0xFFFC;
            it.src_begin = 0;
            it.src_end = static_cast<uint32_t>(run.text.size());
            it.width = run.text.empty() ? 0 : metrics.shape_run(run.text, info.fmt.font, info.style).width_twips;
            stamp_vertical(it, info);
            items.push_back(std::move(it));
            continue;
        }

        // Plain text: split at tabs and manual line breaks, shape the rest.
        const std::string& t = run.text;
        std::size_t seg_begin = 0;
        for (std::size_t i = 0; i < t.size();) {
            const std::size_t start = i;
            const char32_t cp = uni::decode_next(t, i);
            const bool is_tab = cp == '\t';
            const bool is_brk = cp == '\n' || cp == '\r' || cp == 0x0B || cp == 0x0C || cp == 0x2028 ||
                                cp == 0x2029 || cp == 0x85;
            if (!is_tab && !is_brk) continue;
            if (start > seg_begin) add_text_segment(r, t, seg_begin, start);
            if (cp == '\r' && i < t.size() && t[i] == '\n') ++i;
            Item it;
            it.kind = is_tab ? Kind::kTab : Kind::kBreak;
            it.run = r;
            it.cp = cp;
            it.src_begin = static_cast<uint32_t>(start);
            it.src_end = static_cast<uint32_t>(i);
            stamp_vertical(it, info);
            items.push_back(std::move(it));
            seg_begin = i;
        }
        if (t.size() > seg_begin) add_text_segment(r, t, seg_begin, t.size());
    }

    const std::size_t n = items.size();

    // ------------------------------------------------------------------
    // 3. Paragraph-wide analysis: break opportunities, bidi, hyphenation.
    // ------------------------------------------------------------------
    std::vector<char32_t> cps(n);
    for (std::size_t i = 0; i < n; ++i) cps[i] = items[i].cp;
    std::vector<uni::BreakOpportunity> brk = uni::compute_line_breaks(cps);
    if (!opts.enable_soft_hyphen)
        for (std::size_t i = 0; i < n; ++i)
            if (items[i].shy) brk[i] = uni::BreakOpportunity::kNone;

    bool paragraph_rtl = false;
    if (opts.base_direction == BaseDirection::kRtl) paragraph_rtl = true;
    else if (opts.base_direction == BaseDirection::kAuto) paragraph_rtl = uni::detect_base_rtl(cps);
    const bool bidi_active = paragraph_rtl || uni::has_rtl_content(cps);
    if (bidi_active) {
        const std::vector<uint8_t> levels = uni::resolve_bidi_levels(cps, paragraph_rtl);
        for (std::size_t i = 0; i < n; ++i) items[i].level = levels[i];
    }

    if (opts.hyphenator != nullptr && n > 0) {
        // Language per run: callback > run member > paragraph member > options.language.
        std::vector<std::string> run_language(paragraph.runs.size());
        const std::string paragraph_language(detail::language_hint(paragraph));
        for (uint32_t r = 0; r < paragraph.runs.size(); ++r) {
            std::string lang;
            if (opts.language_resolver) lang = opts.language_resolver(paragraph, r);
            if (lang.empty()) lang = std::string(detail::language_hint(paragraph.runs[r]));
            if (lang.empty()) lang = paragraph_language;
            if (lang.empty()) lang = opts.language;
            run_language[r] = std::move(lang);
        }
        auto has_igbo_letter = [](const std::string& word) {
            for (char32_t c : uni::decode_utf8(word))
                if (c == 0x1ECA || c == 0x1ECB || c == 0x1ECC || c == 0x1ECD || c == 0x1EE4 || c == 0x1EE5 ||
                    c == 0x1E44 || c == 0x1E45)
                    return true;
            return false;
        };
        for (std::size_t a = 0; a < n;) {
            auto is_word_item = [&](const Item& it) {
                return it.kind == Kind::kGlyph && !it.space && !it.zero_text && uni::is_letter(it.cp);
            };
            if (!is_word_item(items[a])) { ++a; continue; }
            std::size_t b = a;
            while (b < n && is_word_item(items[b])) ++b;
            const std::size_t len = b - a;
            if (len >= opts.hyphenation_min_word_length) {
                std::string word;
                std::vector<uint32_t> ends(len);
                for (std::size_t k = 0; k < len; ++k) {
                    const Item& it = items[a + k];
                    word.append(paragraph.runs[it.run].text, it.src_begin, it.src_end - it.src_begin);
                    ends[k] = static_cast<uint32_t>(word.size());
                }
                const std::string& word_language =
                    (opts.igbo_orthography_detection && has_igbo_letter(word)) ? opts.igbo_language_tag
                                                                                : run_language[items[a].run];
                for (uint32_t point : opts.hyphenator->break_points(word, word_language)) {
                    const auto pos = std::lower_bound(ends.begin(), ends.end(), point);
                    if (pos == ends.end() || *pos != point) continue;
                    const std::size_t k = static_cast<std::size_t>(pos - ends.begin());
                    const std::size_t prefix = k + 1, suffix = len - prefix;
                    if (prefix < opts.hyphenation_min_prefix || suffix < opts.hyphenation_min_suffix) continue;
                    items[a + k].hyphen_after = true;
                    if (brk[a + k] == uni::BreakOpportunity::kNone) brk[a + k] = uni::BreakOpportunity::kAllowed;
                }
            }
            a = b;
        }
    }

    // ------------------------------------------------------------------
    // 4. Geometry: indents and tab stops.
    // ------------------------------------------------------------------
    const model::Indent& indent = para_format.indent;
    const int64_t first_line_offset = static_cast<int64_t>(indent.first_line) - indent.hanging;
    const int64_t right_edge = static_cast<int64_t>(available_width_twips) - indent.right;
    (void)right_edge;

    auto origin_for = [&](bool first) -> int64_t {
        return static_cast<int64_t>(indent.left) + (first ? first_line_offset : 0);
    };
    // Track 2.2: optional per-line width from float exclusions (content coords).
    uint32_t y_cursor = 0;
    uint32_t prev_line_height = 240; // ~12pt band hint until first line height is known
    auto width_for = [&](bool first) -> int64_t {
        int64_t column = static_cast<int64_t>(available_width_twips);
        if (dynamic_width) {
            const uint32_t dyn = (*dynamic_width)(first, y_cursor, prev_line_height);
            column = std::min(column, static_cast<int64_t>(dyn));
        }
        const int64_t edge = column - indent.right;
        return std::max<int64_t>(edge - origin_for(first), opts.min_line_width_twips);
    };

    std::vector<TabStop> stops;
    if (para_format.tab_stops.has_value()) {
        for (const auto& s : *para_format.tab_stops) {
            if (s.position_twips < 0) continue;
            TabStop ts;
            ts.pos = s.position_twips;
            ts.align = s.alignment;
            ts.leader = s.leader;
            stops.push_back(ts);
        }
    }
    if (indent.hanging > 0) { // Word: the hanging indent position acts as a tab stop on the first line
        TabStop ts;
        ts.pos = indent.left;
        ts.implicit_first_line_only = true;
        stops.push_back(ts);
    }
    std::stable_sort(stops.begin(), stops.end(), [](const TabStop& a, const TabStop& b) { return a.pos < b.pos; });

    auto following_width = [&](std::size_t tab_index, bool decimal) -> int64_t {
        int64_t sum = 0, trailing = 0, comma_sum = -1;
        for (std::size_t j = tab_index + 1; j < n; ++j) {
            const Item& f = items[j];
            if (f.kind == Kind::kTab || f.kind == Kind::kBreak) break;
            if (decimal && f.kind == Kind::kGlyph) {
                if (f.cp == '.') return sum;
                if (f.cp == ',' && comma_sum < 0) comma_sum = sum;
            }
            sum += f.width;
            trailing = (f.kind == Kind::kGlyph && f.space) ? trailing + f.width : 0;
        }
        if (decimal && comma_sum >= 0) return comma_sum;
        return sum - trailing;
    };

    auto resolve_tab = [&](std::size_t index, bool first, int64_t origin, int64_t x) -> int32_t {
        const int64_t xm = origin + x;
        const TabStop* stop = nullptr;
        for (const TabStop& s : stops) {
            if (s.implicit_first_line_only && !first) continue;
            if (s.pos > xm) { stop = &s; break; }
        }
        int64_t target;
        model::TabAlignment align = model::TabAlignment::kLeft;
        model::TabLeader leader = model::TabLeader::kNone;
        if (stop != nullptr) {
            target = stop->pos;
            align = stop->align;
            leader = stop->leader;
        } else {
            const int64_t dt = std::max<int64_t>(1, opts.default_tab_twips);
            target = (xm / dt + 1) * dt;
        }
        if (target > right_edge) { // beyond the right margin: clamp, left-aligned
            target = std::max(right_edge, xm);
            align = model::TabAlignment::kLeft;
        }
        int64_t consumed = 0;
        if (is_kRight(align)) consumed = following_width(index, false);
        else if (is_kCenter(align)) consumed = following_width(index, false) / 2;
        else if (is_kDecimal(align)) consumed = following_width(index, true);
        items[index].tab_align = align;
        items[index].tab_leader = leader;
        return static_cast<int32_t>(std::max<int64_t>(0, target - xm - consumed));
    };

    // ------------------------------------------------------------------
    // 5. Greedy line breaking over break opportunities.
    // ------------------------------------------------------------------
    struct LineOut {
        std::size_t end = 0;
        bool forced = false;
        bool hyphen = false;
    };

    auto build_line = [&](std::size_t start, bool first) -> LineOut {
        const int64_t origin = origin_for(first);
        const int64_t avail = width_for(first);
        LineOut out;
        out.end = start;
        int64_t x = 0, content_x = 0;
        bool has_content = false;
        struct Cand { bool valid = false; std::size_t p = 0; bool hyphen = false; } cand;

        for (std::size_t i = start; i < n; ++i) {
            Item& it = items[i];
            if (it.kind == Kind::kBreak) { out.end = i + 1; out.forced = true; return out; }

            int64_t w = it.width;
            if (it.kind == Kind::kTab) {
                w = resolve_tab(i, first, origin, x);
                it.width = static_cast<int32_t>(w);
            }
            const bool is_content = !(it.kind == Kind::kGlyph && it.space);
            if (is_content && has_content && x + w > avail) {
                if (cand.valid) { out.end = cand.p; out.hyphen = cand.hyphen; return out; }
                if (opts.break_long_words) { out.end = i; return out; }
            }
            x += w;
            if (is_content) { has_content = true; content_x = x; }

            if (i + 1 < n && has_content && brk[i] == uni::BreakOpportunity::kAllowed) {
                if (it.shy || it.hyphen_after) {
                    if (content_x + hyphen_width(it.run) <= avail) cand = {true, i + 1, true};
                } else {
                    cand = {true, i + 1, false};
                }
            }
        }
        out.end = n;
        return out;
    };

    // ------------------------------------------------------------------
    // 6. Emit lines.
    // ------------------------------------------------------------------
    std::vector<LineBox> lines;
    const bool rtl_swap = paragraph_rtl && opts.rtl_swaps_alignment;
    const bool align_right_model = is_kRight(para_format.alignment);
    const bool align_center = is_kCenter(para_format.alignment);
    const bool align_justify = para_format.alignment == model::Alignment::kJustify;

    std::size_t pos = 0;
    bool first = true;
    bool last_forced = false;
    do {
        const LineOut out = build_line(pos, first);
        const std::size_t start = pos;
        const std::size_t end = out.end;
        const int64_t avail = width_for(first);
        const int64_t origin = origin_for(first);

        // Trailing spaces hang.
        const std::size_t content_end = out.forced ? end - 1 : end;
        std::size_t hang_begin = content_end;
        while (hang_begin > start && items[hang_begin - 1].kind == Kind::kGlyph && items[hang_begin - 1].space)
            --hang_begin;

        // Vertical metrics.
        int32_t max_asc = 0, max_desc = 0, max_gap = 0;
        for (std::size_t k = start; k < end; ++k) {
            max_asc = std::max(max_asc, items[k].ascent);
            max_desc = std::max(max_desc, items[k].descent);
            max_gap = std::max(max_gap, items[k].gap);
        }
        if (start == end) {
            const RunInfo& hint = (start > 0) ? infos[items[start - 1].run] : default_info;
            max_asc = hint.ascent;
            max_desc = hint.descent;
            max_gap = hint.gap;
        }
        const int32_t natural = std::max<int32_t>(1, max_asc + max_desc + max_gap);
        int32_t height = natural;
        switch (para_format.spacing.line_rule) {
            case model::LineRule::kOnePtFive: height = lround32(natural * 1.5); break;
            case model::LineRule::kDouble: height = natural * 2; break;
            case model::LineRule::kAtLeast: height = std::max<int32_t>(natural, std::max<int32_t>(0, para_format.spacing.line)); break;
            case model::LineRule::kExact: height = para_format.spacing.line > 0 ? static_cast<int32_t>(para_format.spacing.line) : natural; break;
            case model::LineRule::kMultiple:
                if (para_format.spacing.line > 0)
                    height = static_cast<int32_t>(std::max<int64_t>(1, static_cast<int64_t>(natural) * para_format.spacing.line / 240));
                break;
            case model::LineRule::kSingle:
            default: break;
        }
        int32_t baseline;
        if (para_format.spacing.line_rule == model::LineRule::kExact && para_format.spacing.line > 0)
            baseline = lround32(static_cast<double>(height) * max_asc / natural);
        else
            baseline = std::max<int32_t>(0, height - max_desc - max_gap);

        // Atoms (logical order), merging adjacent same-run same-level graphemes.
        LineBox lb;
        lb.paragraph_id = paragraph.paragraph_id;
        bool last_mergeable = false;
        int64_t content_width = 0, hanging_width = 0;
        uint32_t space_count = 0;
        for (std::size_t k = start; k < end; ++k) {
            const Item& it = items[k];
            const RunInfo& info = infos[it.run];
            const auto& run = paragraph.runs[it.run];
            const bool hanging = (k >= hang_begin && k < content_end);

            if (it.kind == Kind::kBreak) {
                InlineAtom a;
                a.run_id = run.run_id; a.hyperlink_id = run.hyperlink_id.value_or(""); a.run_index = it.run; a.is_line_break = true;
                a.source_begin = it.src_begin; a.source_end = it.src_end; a.bidi_level = it.level;
                apply_render_style(a, info);
                lb.atoms.push_back(std::move(a));
                last_mergeable = false;
                continue;
            }
            if (it.kind == Kind::kTab) {
                InlineAtom a;
                a.run_id = run.run_id; a.hyperlink_id = run.hyperlink_id.value_or(""); a.run_index = it.run; a.text = "\t"; a.width_twips = static_cast<uint32_t>(it.width);
                a.is_tab = true; a.tab_leader = it.tab_leader; a.tab_alignment = it.tab_align;
                a.source_begin = it.src_begin; a.source_end = it.src_end; a.bidi_level = it.level;
                a.effective_size_pt = info.style.size_pt;
                content_width += it.width;
                lb.atoms.push_back(std::move(a));
                last_mergeable = false;
                continue;
            }
            if (it.kind == Kind::kObject) {
                InlineAtom a;
                a.run_id = run.run_id; a.hyperlink_id = run.hyperlink_id.value_or(""); a.run_index = it.run; a.width_twips = static_cast<uint32_t>(it.width);
                a.bidi_level = it.level; apply_render_style(a, info); a.baseline_shift_twips = info.shift;
                if (run.image_resource_id.has_value()) {
                    a.is_image = true; a.image_resource_id = *run.image_resource_id;
                    a.source_begin = it.src_begin; a.source_end = it.src_end;
                    a.image_width_twips = static_cast<uint32_t>(it.width);
                    a.image_height_twips = static_cast<uint32_t>(std::max(0, it.ascent));
                } else {
                    a.text = run.text.substr(it.src_begin, it.src_end - it.src_begin); a.display_text = render_text(a.text, info.style); a.source_begin = it.src_begin; a.source_end = it.src_end;
                    if (run.note_ref.has_value()) { a.is_note_marker = true; a.note_kind = run.note_ref->kind; a.note_id = run.note_ref->note_id; }
                    if (run.field_ref.has_value()) { a.is_field_ref = true; a.field_id = run.field_ref->field_id; }
                }
                content_width += it.width;
                lb.atoms.push_back(std::move(a));
                last_mergeable = false;
                continue;
            }

            // Glyph item.
            const bool standalone = it.space || it.shy || it.zero_text;
            if (!standalone && last_mergeable && !lb.atoms.empty() && lb.atoms.back().run_index == it.run &&
                lb.atoms.back().bidi_level == it.level && lb.atoms.back().source_end == it.src_begin) {
                InlineAtom& a = lb.atoms.back();
                a.text.append(run.text, it.src_begin, it.src_end - it.src_begin);
                a.display_text += render_text(std::string_view(run.text).substr(it.src_begin, it.src_end - it.src_begin), info.style);
                a.width_twips += static_cast<uint32_t>(it.width);
                a.source_end = it.src_end;
                if (opts.record_cluster_advances) { a.cluster_advances.push_back(it.width); a.cluster_source_ends.push_back(it.src_end); }
            } else {
                InlineAtom a;
                a.run_id = run.run_id; a.hyperlink_id = run.hyperlink_id.value_or(""); a.run_index = it.run; a.width_twips = static_cast<uint32_t>(it.width);
                a.source_begin = it.src_begin; a.source_end = it.src_end; a.bidi_level = it.level;
                apply_render_style(a, info); a.baseline_shift_twips = info.shift;
                a.is_space = it.space; a.is_soft_hyphen = it.shy; a.is_hanging = hanging;
                if (!it.zero_text) { a.text = run.text.substr(it.src_begin, it.src_end - it.src_begin); a.display_text = render_text(a.text, info.style); }
                if (opts.record_cluster_advances) { a.cluster_advances.push_back(it.width); a.cluster_source_ends.push_back(it.src_end); }
                lb.atoms.push_back(std::move(a));
                last_mergeable = !standalone;
            }
            if (hanging) hanging_width += it.width;
            else {
                content_width += it.width;
                if (it.space) ++space_count;
            }
        }

        if (out.hyphen && end > start) {
            const Item& last = items[end - 1];
            const RunInfo& info = infos[last.run];
            InlineAtom a;
            a.run_id = paragraph.runs[last.run].run_id; a.hyperlink_id = paragraph.runs[last.run].hyperlink_id.value_or(""); a.run_index = last.run; a.text = "-";
            a.width_twips = static_cast<uint32_t>(hyphen_width(last.run));
            a.source_begin = a.source_end = last.src_end; a.bidi_level = last.level;
            a.is_inserted_hyphen = true; apply_render_style(a, info); a.baseline_shift_twips = info.shift;
            content_width += a.width_twips;
            lb.atoms.push_back(std::move(a));
            lb.ends_with_hyphen = true;
        }

        lb.content_width_twips = static_cast<uint32_t>(std::max<int64_t>(0, content_width));
        lb.hanging_width_twips = static_cast<uint32_t>(std::max<int64_t>(0, hanging_width));
        lb.height_twips = static_cast<uint32_t>(std::max<int32_t>(1, height));
        lb.baseline_twips = static_cast<uint32_t>(std::min<int32_t>(baseline, height));

        lb.descent_twips = lb.height_twips - lb.baseline_twips;

        // Wave 20: optional full glyph-run capture. One shape_glyph_run call per
        // atom keeps the public contract simple; a later optimisation can batch
        // by run_id. Inserted hyphens and pure-image atoms are skipped.
        if (opts.record_glyph_runs) {
            for (InlineAtom& a : lb.atoms) {
                if (a.is_image || a.is_tab || a.is_line_break) continue;
                if (a.display_text.empty() && a.text.empty()) continue;
                const std::string& display = a.display_text.empty() ? a.text : a.display_text;
                const std::string& source  = a.text.empty() ? display : a.text;
                const RunInfo* info = nullptr;
                if (a.run_index < infos.size()) info = &infos[a.run_index];
                model::FontRef font;
                TextStyle style;
                std::string locale = a.language;
                if (info) {
                    font = info->fmt.font;
                    style = info->style;
                    if (locale.empty()) locale = info->language;
                } else {
                    font.family = a.font_family;
                    style.size_pt = a.effective_size_pt > 0 ? a.effective_size_pt : 11.0f;
                    style.bold = a.bold;
                    style.italic = a.italic;
                    style.small_caps = a.small_caps;
                    style.all_caps = a.all_caps;
                    style.character_spacing_pt = a.character_spacing_pt;
                }
                GlyphShapedRun gsr = metrics.shape_glyph_run(
                    display, source, font, style, locale, a.bidi_level);
                a.glyph_runs = std::move(gsr.runs);
                // Keep cluster_advances in sync when the editor flag is also on.
                if (opts.record_cluster_advances && a.cluster_advances.empty() && !a.glyph_runs.empty()) {
                    for (const auto& gr : a.glyph_runs) {
                        for (std::size_t ci = 0; ci + 1 < gr.cluster_map.size(); ++ci) {
                            int32_t adv = 0;
                            for (uint32_t gi = gr.cluster_map[ci]; gi < gr.cluster_map[ci + 1]; ++gi)
                                adv += gr.glyphs[gi].advance_twips;
                            a.cluster_advances.push_back(adv);
                            a.cluster_source_ends.push_back(a.source_end); // coarse; refined later
                        }
                    }
                }
            }
        }

        const int64_t excl_offset = dynamic_offset ? static_cast<int64_t>((*dynamic_offset)(first, y_cursor, prev_line_height)) : 0;
        lb.line_start_offset_twips = static_cast<uint32_t>(std::max<int64_t>(0, origin + excl_offset));
        lb.available_width_twips = static_cast<uint32_t>(avail);
        lb.ends_with_forced_break = out.forced;
        lb.paragraph_rtl = paragraph_rtl;

        // Justification: spaces before the last tab stop must not expand, or tab alignment shifts.
        int64_t last_tab_atom = -1;
        for (std::size_t a = 0; a < lb.atoms.size(); ++a) if (lb.atoms[a].is_tab) last_tab_atom = static_cast<int64_t>(a);
        uint32_t justifiable_spaces = 0;
        for (std::size_t a = 0; a < lb.atoms.size(); ++a)
            if (static_cast<int64_t>(a) > last_tab_atom && lb.atoms[a].is_space && !lb.atoms[a].is_hanging) ++justifiable_spaces;
        const bool is_last_line = (end >= n) && !out.forced;
        bool justified = false;
        if (align_justify && !is_last_line && (!out.forced || opts.justify_lines_ending_in_break) &&
            static_cast<int64_t>(lb.content_width_twips) < avail && justifiable_spaces > 0) {
            lb.justification_space_count = justifiable_spaces;
            lb.justification_extra_twips = static_cast<uint32_t>(avail - lb.content_width_twips);
            justified = true;
        }

        // Alignment offset (start/end swapped in RTL paragraphs).
        if (!justified && static_cast<int64_t>(lb.content_width_twips) < avail) {
            const int64_t spare = avail - lb.content_width_twips;
            if (align_center) lb.leading_indent_twips = static_cast<uint32_t>(spare / 2);
            else {
                const bool to_right = rtl_swap ? !align_right_model : align_right_model;
                lb.leading_indent_twips = to_right ? static_cast<uint32_t>(spare) : 0;
            }
        }

        // Visual order (bidi) and x positions.
        std::vector<uint32_t> order;
        if (bidi_active) {
            std::vector<uint32_t> body;
            std::vector<uint8_t> levels;
            std::vector<uint32_t> hang;
            const uint8_t base_level = paragraph_rtl ? 1 : 0;
            for (uint32_t a = 0; a < lb.atoms.size(); ++a) {
                if (lb.atoms[a].is_hanging) { hang.push_back(a); continue; }
                body.push_back(a);
                // L1: tabs and line breaks take the paragraph level.
                levels.push_back((lb.atoms[a].is_tab || lb.atoms[a].is_line_break) ? base_level : lb.atoms[a].bidi_level);
            }
            const std::vector<uint32_t> reordered = uni::reorder_visual(levels);
            order.reserve(lb.atoms.size());
            for (uint32_t r : reordered) order.push_back(body[r]);
            order.insert(order.end(), hang.begin(), hang.end());
            bool identity = true;
            for (uint32_t k = 0; k < order.size(); ++k) if (order[k] != k) { identity = false; break; }
            if (!identity) lb.visual_order = order;
            else order.clear();
        }
        {
            std::vector<uint32_t> space_rank(lb.atoms.size(), 0);
            uint32_t rank = 0;
            for (uint32_t a = 0; a < lb.atoms.size(); ++a)
                if (static_cast<int64_t>(a) > last_tab_atom && lb.atoms[a].is_space && !lb.atoms[a].is_hanging) space_rank[a] = rank++;
            int64_t xcur = 0;
            auto place = [&](uint32_t a) {
                InlineAtom& at = lb.atoms[a];
                at.x_twips = static_cast<int32_t>(xcur);
                xcur += at.width_twips;
                if (justified && static_cast<int64_t>(a) > last_tab_atom && at.is_space && !at.is_hanging) xcur += lb.justification_extra_for_space(space_rank[a]);
            };
            if (lb.visual_order.empty()) for (uint32_t a = 0; a < lb.atoms.size(); ++a) place(a);
            else for (uint32_t a : lb.visual_order) place(a);
        }

        prev_line_height = std::max<uint32_t>(1u, lb.height_twips);
        y_cursor += prev_line_height;
        lines.push_back(std::move(lb));
        pos = end;
        first = false;
        last_forced = out.forced;
    } while (pos < n || (pos == n && last_forced));

    lines.front().is_paragraph_start = true;
    lines.back().is_paragraph_end = true;
    if (!para_format.list_label.empty()) {
        lines.front().list_label = para_format.list_label;
        lines.front().list_label_x = static_cast<uint32_t>(std::max<int32_t>(0, para_format.indent.left - static_cast<int32_t>(para_format.list_label_indent)));
    }
    return lines;
}

} // namespace idoc::layout
