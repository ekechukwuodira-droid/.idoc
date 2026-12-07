// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
// Tables — §9. Pure data, no I/O.
//
// Table borders, shading, cell margins and row geometry are modeled as
// concrete structures. Legacy raw payload slots remain for compatibility
// with older/foreign producers.
//
// RESOLVED: `Cell.content` (`Block[]` -- paragraphs or nested tables) now
// uses the reference format decided in model/content_ref.hpp -- see that
// file for the full reasoning. A cell containing another table is just a
// ContentRef with type == kTable; no special-casing needed.
//
// ASSUMPTION FLAGGED: Column width is described only as "width per
// column (twips), can be % or fixed" -- read as a tagged value (fixed
// twips OR a percentage of table width), not two separate fields. Percent
// is modeled as a float (e.g. 33.33 means 33.33%) rather than a
// fixed-point encoding, since the spec doesn't specify decimal precision
// either way.
//
// `CellVerticalAlign` (Top | Center | Bottom) is a distinct type from
// `TextVerticalAlign` (Baseline | Superscript | Subscript, §6) despite
// the spec calling both "VerticalAlign" -- same collision-avoidance
// treatment as that one.

#include "idoc/model/content_ref.hpp" // ContentRef
#include "idoc/model/paragraph.hpp"   // Alignment
#include "idoc/model/formatting.hpp"
#include "idoc/model/theme.hpp" // Color

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace idoc::model {

enum class LayoutAlgorithm : uint8_t {
    kFixed = 0,
    kAutoFit = 1,
};

struct TableProperties {
    Alignment alignment = Alignment::kLeft;
    std::optional<BorderSet> borders;
    std::optional<Shading> default_shading;
    std::optional<Color> shading_color;
    std::optional<std::vector<uint8_t>> borders_raw;
    std::optional<std::vector<uint8_t>> default_shading_raw;
    LayoutAlgorithm layout = LayoutAlgorithm::kFixed;
    bool repeat_header_rows = false;
    uint32_t preferred_width_twips = 0;
    int32_t indent_twips = 0;
    uint32_t cell_margin_top_twips = 0;
    uint32_t cell_margin_bottom_twips = 0;
    uint32_t cell_margin_left_twips = 0;
    uint32_t cell_margin_right_twips = 0;

    bool operator==(const TableProperties& other) const {
        return alignment == other.alignment && borders == other.borders && default_shading == other.default_shading &&
               shading_color == other.shading_color && borders_raw == other.borders_raw &&
               default_shading_raw == other.default_shading_raw && layout == other.layout &&
               repeat_header_rows == other.repeat_header_rows && preferred_width_twips == other.preferred_width_twips &&
               indent_twips == other.indent_twips && cell_margin_top_twips == other.cell_margin_top_twips &&
               cell_margin_bottom_twips == other.cell_margin_bottom_twips && cell_margin_left_twips == other.cell_margin_left_twips &&
               cell_margin_right_twips == other.cell_margin_right_twips;
    }
};

// See ASSUMPTION FLAGGED note above.
struct Column {
    enum class WidthType : uint8_t {
        kFixed = 0,   // width_twips is authoritative
        kPercent = 1, // width_percent is authoritative
    };

    WidthType width_type = WidthType::kFixed;
    uint32_t width_twips = 0;
    float width_percent = 0.0f;

    bool operator==(const Column& other) const {
        return width_type == other.width_type && width_twips == other.width_twips &&
               width_percent == other.width_percent;
    }
};

enum class MergeRole : uint8_t {
    kNone = 0,
    kOrigin = 1,
    kContinuation = 2,
};

enum class CellVerticalAlign : uint8_t {
    kTop = 0,
    kCenter = 1,
    kBottom = 2,
};

struct Cell {
    std::string cell_id;
    int32_t col_span = 1;
    int32_t row_span = 1;
    MergeRole merge_role = MergeRole::kNone;
    std::optional<Shading> shading;
    std::optional<BorderSet> borders;
    std::optional<std::vector<uint8_t>> shading_raw; // legacy extension payload
    std::optional<Color> shading_color; // compatibility shorthand for solid fill
    std::optional<std::vector<uint8_t>> borders_raw; // legacy extension payload
    uint32_t margin_top_twips = 0;
    uint32_t margin_bottom_twips = 0;
    uint32_t margin_left_twips = 0;
    uint32_t margin_right_twips = 0;
    CellVerticalAlign vertical_align = CellVerticalAlign::kTop;
    // Block[] (Paragraph | Table) -- see model/content_ref.hpp.
    std::vector<ContentRef> content;

    bool operator==(const Cell& other) const {
        return cell_id == other.cell_id && col_span == other.col_span &&
               row_span == other.row_span && merge_role == other.merge_role &&
               shading == other.shading && borders == other.borders && shading_raw == other.shading_raw &&
               shading_color == other.shading_color && borders_raw == other.borders_raw &&
               margin_top_twips == other.margin_top_twips && margin_bottom_twips == other.margin_bottom_twips &&
               margin_left_twips == other.margin_left_twips && margin_right_twips == other.margin_right_twips &&
               vertical_align == other.vertical_align && content == other.content;
    }
};

struct Row {
    std::string row_id;
    bool is_header_row = false;
    bool cant_split = false;
    std::optional<uint32_t> height_twips;
    bool exact_height = false;
    std::vector<Cell> cells;

    bool operator==(const Row& other) const {
        return row_id == other.row_id && is_header_row == other.is_header_row &&
               cant_split == other.cant_split && height_twips == other.height_twips && exact_height == other.exact_height && cells == other.cells;
    }
};

struct Table {
    std::string table_id;
    TableProperties props;
    std::vector<Column> columns;
    std::vector<Row> rows;

    bool operator==(const Table& other) const {
        return table_id == other.table_id && props == other.props &&
               columns == other.columns && rows == other.rows;
    }
};

// Physical container layout's "Block 6: Tables".
struct Tables {
    std::vector<Table> tables;

    bool operator==(const Tables& other) const {
        return tables == other.tables;
    }
};

} // namespace idoc::model
