// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
// Private to the LayoutPaginator implementation files. Not installed, not part of the public API.
#pragma once

#include "idoc/layout/layout_paginator.hpp"
#include "idoc/layout/exclusion.hpp"
#include <algorithm>
#include <memory>
#include <limits>
#include <unordered_map>
#include <unordered_set>
#include <tuple>

namespace idoc::layout::detail {

inline constexpr uint32_t kDefaultPageWidth = 12240;  // 8.5in
inline constexpr uint32_t kDefaultPageHeight = 15840; // 11in
inline constexpr uint32_t kDefaultMargin = 1440;      // 1in
inline constexpr uint32_t kMinimumContentHeight = 1;

struct ParagraphLayout {
    const model::Paragraph* paragraph = nullptr;
    std::vector<LineBox> lines;
    uint32_t height = 0;
    bool keep_with_next = false;
    bool keep_lines_together = false;
    bool page_break_before = false;
    uint32_t widow_lines = 2;
    uint32_t orphan_lines = 2;
    std::vector<std::pair<model::NoteKind, std::string>> note_refs;
    uint32_t before = 0;
    uint32_t after = 0;
};

inline uint32_t clamp_margin(int32_t value) {
    return value < 0 ? 0u : static_cast<uint32_t>(value);
}

inline uint32_t spacing_before(const resolve::ResolvedParagraphFormat& pf) {
    return pf.spacing.before;
}

inline uint32_t spacing_after(const resolve::ResolvedParagraphFormat& pf) {
    return pf.spacing.after;
}

inline uint64_t paragraph_layout_context_key(const resolve::ResolvedParagraphFormat& pf,
                                     const LineBreakerOptions& options) {
    uint64_t h = 1469598103934665603ULL;
    auto mix = [&](uint64_t v) { h ^= v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2); };
    auto pod = [&](const auto& value) {
        const auto* bytes = reinterpret_cast<const uint8_t*>(&value);
        for (size_t i=0;i<sizeof(value);++i) mix(bytes[i]);
    };
    auto enum_value = [&](auto value) { using T=decltype(value); const auto raw=static_cast<std::underlying_type_t<T>>(value); pod(raw); };
    pod(static_cast<uint32_t>(pf.indent.left)); pod(static_cast<uint32_t>(pf.indent.right));
    pod(static_cast<uint32_t>(pf.indent.first_line)); pod(static_cast<uint32_t>(pf.indent.hanging));
    pod(pf.spacing.before); pod(pf.spacing.after); pod(static_cast<uint32_t>(pf.spacing.line));
    enum_value(pf.spacing.line_rule); enum_value(pf.alignment);
    pod(pf.keep_with_next); pod(pf.keep_lines_together); pod(pf.page_break_before);
    pod(pf.widow_lines); pod(pf.orphan_lines);
    pod(pf.list_label_indent); for (unsigned char ch : pf.list_label) mix(ch);
    if (pf.tab_stops) {
        pod(static_cast<uint32_t>(pf.tab_stops->size()));
        for (const auto& t : *pf.tab_stops) {
            pod(static_cast<uint32_t>(t.position_twips));
            enum_value(t.alignment); enum_value(t.leader);
        }
    } else pod(0u);
    pod(options.break_long_words); pod(options.enable_soft_hyphen);
    pod(options.default_tab_twips); pod(options.min_line_width_twips);
    pod(options.script_size_scale); pod(options.superscript_raise_ratio); pod(options.subscript_lower_ratio);
    pod(options.language.size()); for (unsigned char c : options.language) pod(c);
    return h;
}

inline std::string roman_number(uint32_t value, bool upper) {
    static const std::pair<uint32_t, const char*> values[] = {
        {1000, "M"}, {900, "CM"}, {500, "D"}, {400, "CD"},
        {100, "C"}, {90, "XC"}, {50, "L"}, {40, "XL"},
        {10, "X"}, {9, "IX"}, {5, "V"}, {4, "IV"}, {1, "I"}
    };
    if (value == 0) {
        return "0";
    }

    std::string out;
    for (const auto& v : values) {
        while (value >= v.first) {
            out += v.second;
            value -= v.first;
        }
    }

    if (!upper) {
        for (auto& c : out) {
            if (c >= 'A' && c <= 'Z') {
                c = static_cast<char>(c - 'A' + 'a');
            }
        }
    }
    return out;
}

inline std::string alpha_number(uint32_t value, bool upper) {
    if (value == 0) {
        return "";
    }

    std::string out;
    while (value) {
        --value;
        out.push_back(static_cast<char>((upper ? 'A' : 'a') + (value % 26)));
        value /= 26;
    }
    std::reverse(out.begin(), out.end());
    return out;
}
inline std::string note_label(const model::Note& note, uint32_t number) {
    const auto fmt = note.number_format.value_or(model::NumberFormat::kDecimal);
    switch (fmt) {
        case model::NumberFormat::kUpperRoman: return roman_number(number,true);
        case model::NumberFormat::kLowerRoman: return roman_number(number,false);
        case model::NumberFormat::kUpperLetter: return alpha_number(number,true);
        case model::NumberFormat::kLowerLetter: return alpha_number(number,false);
        case model::NumberFormat::kOrdinal: { uint32_t mod100=number%100; const char* s=(mod100>=11&&mod100<=13)?"th":(number%10==1?"st":number%10==2?"nd":number%10==3?"rd":"th"); return std::to_string(number)+s; }
        default: return std::to_string(number);
    }
}

struct MeasuredTable;

struct TableCellMeasure {
    const model::Cell* cell = nullptr;
    std::size_t row = 0;
    std::size_t col = 0;
    std::size_t col_span = 1;
    std::size_t row_span = 1;
    std::vector<LineBox> lines;
    std::vector<std::unique_ptr<MeasuredTable>> nested_tables;
    uint32_t content_height = 0;
};

struct TableRowMeasure {
    const model::Row* row = nullptr;
    std::vector<TableCellMeasure> cells;
    uint32_t height = 0;
    bool has_row_span = false;
};

struct MeasuredTable {
    const model::Table* table = nullptr;
    uint32_t width = 0;
    std::vector<uint32_t> column_widths;
    std::vector<TableRowMeasure> rows;
};

inline uint32_t sum_widths(const std::vector<uint32_t>& widths, std::size_t start, std::size_t count) {
    uint64_t total = 0;
    const std::size_t end = std::min(widths.size(), start + count);
    for (std::size_t i = start; i < end; ++i) total += widths[i];
    return static_cast<uint32_t>(std::min<uint64_t>(total, std::numeric_limits<uint32_t>::max()));
}



// Wave 22 — recursive table-fragment cursor. A cursor is a tree: the row
// position of this table plus a cursor for every nested table in every cell.
// This prevents deeper nested tables from restarting at row 0 when an ancestor
// table crosses a page/column boundary.
struct TableFragmentCursor {
    std::size_t next_row = 0;
    uint32_t fragment_serial = 0;
    // Per-cell line progress prevents duplicate paragraph lines when a row is
    // resumed solely because a nested descendant continued on another band.
    std::vector<std::size_t> line_cursors;
    std::vector<std::vector<TableFragmentCursor>> nested;
};

struct NestedEmitResult {
    uint32_t height_used = 0;
    std::size_t next_row = 0;
    bool continues = false;
};

// Table measurement and emission, defined in paginator_tables.cpp.
NestedEmitResult emit_measured_table_fragment(const MeasuredTable& mt,
                                              TableFragmentCursor& cursor,
                                              uint32_t table_x,
                                              uint32_t table_y,
                                              uint32_t max_bottom,
                                              uint32_t page_number,
                                              uint32_t column,
                                              std::vector<TableLayout>& out_tables,
                                              uint16_t nesting_depth = 0);
MeasuredTable measure_table(const model::Table& table,
                            const model::DocumentContent& content,
                            const model::Tables& all_tables,
                            const resolve::StyleResolver& resolver,
                            const LineBreaker& breaker,
                            uint32_t available_width,
                            std::vector<std::string>& warnings,
                            int nested_depth = 0);

// The borrowed collaborators LayoutPaginator::layout hands to the later layout passes.
struct PhaseContext {
    const resolve::StyleResolver& resolver;
    const TextMetrics& metrics;
    const LineBreakerOptions& options;
    ParagraphLayoutCache* paragraph_cache;
    const std::unordered_map<std::string, const model::Paragraph*>& by_id;
    const std::vector<const model::Section*>& section_list;
};

// State shared between the footnote and endnote passes.
struct NoteState {
    std::unordered_map<std::string, std::string> labels_by_note;
    std::vector<std::string> ordered_endnotes;
    std::unordered_set<std::string> seen_endnotes;
};

inline std::string note_key(model::NoteKind kind, const std::string& id) {
    return std::string(kind == model::NoteKind::kFootnote ? "f:" : "e:") + id;
}

// Passes that run after the body has been paginated. paginator_notes.cpp, paginator_objects.cpp.
void layout_footnotes(const PhaseContext& ctx, const model::FootnotesEndnotes& notes, DocumentLayoutResult& out, NoteState& st);
void layout_endnotes(const PhaseContext& ctx, const model::FootnotesEndnotes& notes, DocumentLayoutResult& out, NoteState& st);
void place_floating_objects(const model::DocumentObjects* objects, DocumentLayoutResult& out);

} // namespace idoc::layout::detail
