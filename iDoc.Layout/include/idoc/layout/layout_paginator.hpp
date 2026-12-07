// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include "idoc/layout/line_breaker.hpp"
#include "idoc/model/objects.hpp"
#include "idoc/layout/paragraph_layout_cache.hpp"
#include "idoc/layout/layout_fragment.hpp"
#include "idoc/layout/text_metrics.hpp"
#include "idoc/model/paragraph.hpp"
#include "idoc/model/annotations.hpp"
#include "idoc/model/tables.hpp"
#include "idoc/model/sections.hpp"
#include "idoc/model/styles.hpp"
#include "idoc/resolve/style_resolver.hpp"
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include <unordered_map>

namespace idoc::layout {

// A line positioned in a page's main text area. Coordinates are twips from
// the physical page's top-left corner. column is zero based.
struct PositionedLine {
    LayoutObjectId object_id;
    LayoutFragmentId fragment_id;
    std::string paragraph_id;
    uint32_t page = 1;
    uint32_t column = 0;
    uint32_t x_twips = 0;
    uint32_t y_twips = 0;
    LineBox line;
};

struct TableCellLayout {
    LayoutObjectId object_id;
    LayoutFragmentId fragment_id;
    std::string cell_id;
    uint32_t x_twips = 0;
    uint32_t y_twips = 0;
    uint32_t width_twips = 0;
    uint32_t height_twips = 0;
    model::CellVerticalAlign vertical_align = model::CellVerticalAlign::kTop;
    std::optional<model::Color> shading;
    std::optional<model::BorderSet> borders;
    std::vector<PositionedLine> lines;
};

struct TableRowLayout {
    LayoutObjectId object_id;
    LayoutFragmentId fragment_id;
    std::string row_id;
    uint32_t y_twips = 0;
    uint32_t height_twips = 0;
    bool header = false;
    bool continuation = false;
    std::vector<TableCellLayout> cells;
};

struct TableLayout {
    LayoutObjectId object_id;
    LayoutFragmentId fragment_id;
    std::string table_id;
    uint32_t x_twips = 0;
    uint32_t y_twips = 0;
    uint32_t width_twips = 0;
    uint32_t height_twips = 0;
    uint32_t fragment_index = 0;
    // Physical nesting depth: 0 = top-level table, increasing for tables
    // contained by cells. Used by hit-testing and validation.
    uint16_t nesting_depth = 0;
    bool continued_from_previous = false;
    bool continues_after = false;
    // Recursive continuation for nested table fragments. Existing callers can
    // continue to use fragment_index/continued_from_previous while new code
    // follows this semantic continuation chain.
    std::shared_ptr<LayoutContinuation> continuation;
    std::vector<TableRowLayout> rows;
};

struct NoteLineLayout {
    std::string note_id;
    model::NoteKind kind = model::NoteKind::kFootnote;
    uint32_t x_twips = 0;
    uint32_t y_twips = 0;
    uint32_t width_twips = 0;
    uint32_t page = 1;
    bool continuation = false;
    std::string label;
    PositionedLine line;
};

// Track 2 / 2.3 — object geometry after placement (page coordinates).
struct PlacedObjectLayout {
    std::string object_id;
    uint32_t page = 1;
    int32_t x_twips = 0;
    int32_t y_twips = 0;
    uint32_t width_twips = 0;
    uint32_t height_twips = 0;
    model::WrapMode wrap = model::WrapMode::kSquare;
    std::string resource_id;
    std::optional<model::ShapeType> shape_type;
};

struct PageLayout {
    uint32_t page_number = 1;
    uint32_t section_page_number = 1;
    std::string section_id;
    uint32_t width_twips = 12240;
    uint32_t height_twips = 15840;
    model::Margins margins{};
    model::ColumnLayout columns{};
    std::vector<PositionedLine> header_lines;
    std::vector<PositionedLine> lines;
    std::vector<PositionedLine> footer_lines;
    std::vector<NoteLineLayout> note_lines;
    std::vector<TableLayout> tables;
    std::vector<PlacedObjectLayout> objects; // Track 2: floats placed on this page
};

struct DocumentLayoutResult {
    std::vector<PageLayout> pages;
    std::vector<std::string> warnings;
    // Derived field display values produced by the field-resolution stage that
    // precedes publication. Consumers may use these to synchronize the
    // document's cached field presentation without treating it as an authored edit.
    std::unordered_map<std::string, std::string> resolved_field_values;
    // Wave 25: canonical physical fragment hierarchy published after pagination.
    LayoutFragmentTree fragment_tree;
};

class LayoutPaginator final {
public:
    explicit LayoutPaginator(const resolve::StyleResolver& resolver,
                           const TextMetrics& metrics,
                           LineBreakerOptions options = {})
        : resolver_(&resolver), metrics_(&metrics), options_(std::move(options)) {}
    // Both collaborators are borrowed. Temporaries in either position are rejected.
    LayoutPaginator(const resolve::StyleResolver&&, const TextMetrics&, LineBreakerOptions = {}) = delete;
    LayoutPaginator(const resolve::StyleResolver&, const TextMetrics&&, LineBreakerOptions = {}) = delete;

    // Produces deterministic page/column geometry from the canonical IDOC
    // model. No rendering state is persisted and the model is never mutated.
    DocumentLayoutResult layout(const model::Sections& sections,
                                const model::DocumentContent& content,
                                const model::Tables& tables,
                                const model::FootnotesEndnotes& notes,
                                ParagraphLayoutCache* paragraph_cache = nullptr,
                                const model::DocumentObjects* objects = nullptr) const;

    DocumentLayoutResult layout(const model::Sections& sections,
                                const model::DocumentContent& content,
                                const model::Tables& tables,
                                ParagraphLayoutCache* paragraph_cache = nullptr,
                                const model::DocumentObjects* objects = nullptr) const;

    // Compatibility overload for callers that have no table block.
    DocumentLayoutResult layout(const model::Sections& sections,
                                const model::DocumentContent& content,
                                ParagraphLayoutCache* paragraph_cache = nullptr,
                                const model::DocumentObjects* objects = nullptr) const;

private:
    const resolve::StyleResolver* resolver_;
    const TextMetrics* metrics_;
    LineBreakerOptions options_;
};

} // namespace idoc::layout
