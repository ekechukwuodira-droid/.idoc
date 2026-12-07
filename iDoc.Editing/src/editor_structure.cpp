// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
// DocumentEditor: tables, images and drawing objects.
// Shared helpers live in editor_internal.hpp.

#include "editor_internal.hpp"

namespace idoc::editor {
using namespace idoc::model;
using namespace detail;

std::optional<std::string> DocumentEditor::insert_table(uint32_t rows, uint32_t columns, uint32_t preferred_width_twips) {
    if (!tables_ || rows == 0 || columns == 0) return std::nullopt;
    std::optional<std::string> created;
    const bool committed = transaction([&]() {
        auto* story = mutable_story_content(cursor_.position.story);
        if (!story) return false;
        auto pidx = paragraph_index_in_story(cursor_.position.story, cursor_.position.paragraph_id);
        if (!pidx) return false;
        Table table; table.table_id = new_id("tbl-");
        table.props.preferred_width_twips = preferred_width_twips;
        // Word's default cell padding (0.08 in left and right) so text does not touch the cell borders.
        table.props.cell_margin_left_twips = 108; table.props.cell_margin_right_twips = 108;
        table.columns.resize(columns);
        for (auto& c : table.columns) c.width_twips = preferred_width_twips ? preferred_width_twips / columns : 0;
        for (uint32_t r = 0; r < rows; ++r) {
            Row row; row.row_id = new_id("row-");
            for (uint32_t c = 0; c < columns; ++c) {
                Cell cell; cell.cell_id = new_id("cell-");
                Paragraph p; p.paragraph_id = new_id("p-");
                Run run; run.run_id = new_id("r-"); p.runs.push_back(run);
                // Paragraphs in cells are part of DocumentContent, so add them globally and reference them.
                content_.paragraphs.push_back(p);
                cell.content.push_back(ContentRef{ContentType::kParagraph, p.paragraph_id});
                row.cells.push_back(std::move(cell));
            }
            table.rows.push_back(std::move(row));
        }
        tables_->tables.push_back(std::move(table));
        const std::string id = tables_->tables.back().table_id;
        story->insert(story->begin() + static_cast<std::ptrdiff_t>(*pidx + 1), ContentRef{ContentType::kTable, id});
        created = id;
        refresh_index();
        return true;
    });
    return committed ? created : std::nullopt;
}

bool DocumentEditor::add_table_row(const std::string& table_id, bool header_row) {
    return transaction([&]() {
        auto* t = mutable_table(table_id); if (!t || t->columns.empty()) return false;
        Row row; row.row_id = new_id("row-"); row.is_header_row = header_row;
        for (std::size_t c = 0; c < t->columns.size(); ++c) {
            Cell cell; cell.cell_id = new_id("cell-"); Paragraph p; p.paragraph_id = new_id("p-"); Run run; run.run_id = new_id("r-"); p.runs.push_back(run); content_.paragraphs.push_back(p); cell.content.push_back(ContentRef{ContentType::kParagraph,p.paragraph_id}); row.cells.push_back(std::move(cell));
        }
        t->rows.push_back(std::move(row)); return true;
    });
}

bool DocumentEditor::add_table_column(const std::string& table_id, uint32_t width_twips) {
    return transaction([&]() {
        auto* t = mutable_table(table_id); if (!t) return false;
        Column col; col.width_twips = width_twips;
        t->columns.push_back(col);
        for (auto& row : t->rows) { Cell cell; cell.cell_id=new_id("cell-"); Paragraph p; p.paragraph_id=new_id("p-"); Run run; run.run_id=new_id("r-"); p.runs.push_back(run); content_.paragraphs.push_back(p); cell.content.push_back(ContentRef{ContentType::kParagraph,p.paragraph_id}); row.cells.push_back(std::move(cell)); }
        return true;
    });
}

bool DocumentEditor::delete_table_row(const std::string& table_id, std::size_t row_index) {
    return transaction([&]() {
        auto* table = mutable_table(table_id);
        if (!table || row_index >= table->rows.size() || table->rows.size() <= 1) return false;
        table->rows.erase(table->rows.begin() + static_cast<std::ptrdiff_t>(row_index));
        prune_unreferenced_paragraphs();
        return true;
    });
}

bool DocumentEditor::delete_table(const std::string& table_id) {
    if (!tables_) return false;
    return transaction([&]() {
        auto t = std::find_if(tables_->tables.begin(), tables_->tables.end(), [&](const Table& x) { return x.table_id == table_id; });
        if (t == tables_->tables.end()) return false;
        // Find the story that anchors the table and a paragraph next to it for the caret.
        for (auto& sec : sections_.sections) {
            auto& refs = sec.content;
            for (std::size_t i = 0; i < refs.size(); ++i) {
                if (refs[i].type != ContentType::kTable || refs[i].content_id != table_id) continue;
                std::optional<std::string> neighbour; bool at_end = true;
                for (std::size_t k = i; k-- > 0;) if (refs[k].type == ContentType::kParagraph) { neighbour = refs[k].content_id; break; }
                if (!neighbour) for (std::size_t k = i + 1; k < refs.size(); ++k) if (refs[k].type == ContentType::kParagraph) { neighbour = refs[k].content_id; at_end = false; break; }
                refs.erase(refs.begin() + static_cast<std::ptrdiff_t>(i));
                tables_->tables.erase(t);
                prune_unreferenced_paragraphs();
                refresh_index();
                if (neighbour) {
                    if (const auto* p = paragraph(*neighbour)) {
                        const auto pos = position_at_offset(cursor_.position.story, *p, at_end ? paragraph_length(*p) : 0,
                                                            at_end ? PositionAffinity::kUpstream : PositionAffinity::kDownstream);
                        cursor_.set_position(pos);
                    }
                }
                return true;
            }
        }
        return false;
    });
}

bool DocumentEditor::delete_table_column(const std::string& table_id, std::size_t column_index) {
    return transaction([&]() {
        auto* table = mutable_table(table_id);
        if (!table || column_index >= table->columns.size() || table->columns.size() <= 1) return false;
        table->columns.erase(table->columns.begin() + static_cast<std::ptrdiff_t>(column_index));
        for (auto& row : table->rows) {
            if (column_index < row.cells.size())
                row.cells.erase(row.cells.begin() + static_cast<std::ptrdiff_t>(column_index));
        }
        prune_unreferenced_paragraphs();
        return true;
    });
}

bool DocumentEditor::merge_table_cells(const std::string& table_id,
                                        std::size_t row_index,
                                        std::size_t first_column,
                                        std::size_t second_column) {
    return transaction([&]() {
        auto* table = mutable_table(table_id);
        if (!table || row_index >= table->rows.size()) return false;
        auto& cells = table->rows[row_index].cells;
        if (first_column >= cells.size() || second_column >= cells.size() ||
            first_column >= second_column) return false;

        auto& origin = cells[first_column];
        const std::size_t count = second_column - first_column + 1;
        origin.col_span = static_cast<int32_t>(count);
        origin.merge_role = MergeRole::kOrigin;

        // Preserve the contents of cells being absorbed. The old
        // implementation discarded their paragraph references and leaked the
        // globally-owned paragraphs.
        for (std::size_t i = first_column + 1; i <= second_column; ++i) {
            auto& absorbed = cells[i];
            origin.content.insert(origin.content.end(),
                                  absorbed.content.begin(), absorbed.content.end());
        }

        cells.erase(cells.begin() + static_cast<std::ptrdiff_t>(first_column + 1),
                    cells.begin() + static_cast<std::ptrdiff_t>(second_column + 1));
        return true;
    });
}

bool DocumentEditor::set_table_layout(const std::string& table_id, LayoutAlgorithm layout) { return transaction([&](){auto*t=mutable_table(table_id);if(!t)return false;t->props.layout=layout;return true;}); }
bool DocumentEditor::set_table_repeat_header(const std::string& table_id, bool repeat) { return transaction([&](){auto*t=mutable_table(table_id);if(!t)return false;t->props.repeat_header_rows=repeat;return true;}); }

bool DocumentEditor::insert_image(const std::string& resource_id, uint32_t width_twips, uint32_t height_twips) {
    return transaction([&]() {
        if (!index_.find_resource(resource_id)) return false;
        auto* p=mutable_paragraph(cursor_.position.paragraph_id); if(!p)return false;
        std::size_t off=0; if(!position_to_offset(cursor_.position,off))return false;
        Run r; r.run_id=new_id("r-"); r.image_resource_id=resource_id; r.image_width_twips=width_twips; r.image_height_twips=height_twips;
        // An inline picture is one character (U+FFFC OBJECT REPLACEMENT CHARACTER), as in Word: it takes a caret
        // position, Backspace deletes it, and insert_run_at (which ignores empty runs) actually inserts it.
        r.text = "\xEF\xBF\xBC";
        if (!insert_run_at(*p, off, r)) return false;
        // The caret goes after the picture, so typing continues behind it.
        set_cursor_offset(cursor_.position.story, p->paragraph_id, off + 1, false, PositionAffinity::kDownstream);
        return true;
    });
}

bool DocumentEditor::resize_inline_image(const std::string& resource_id, uint32_t width_twips, uint32_t height_twips) {
    return transaction([&]() { bool changed=false; for(auto& p:content_.paragraphs)for(auto& r:p.runs)if(r.image_resource_id&&*r.image_resource_id==resource_id){r.image_width_twips=width_twips;r.image_height_twips=height_twips;changed=true;} return changed; });
}

std::optional<std::string> DocumentEditor::create_floating_image(const std::string& resource_id,
                                                                    uint32_t width_twips,
                                                                    uint32_t height_twips,
                                                                    WrapMode wrap) {
    if (!objects_ || !index_.find_resource(resource_id)) return std::nullopt;
    std::optional<std::string> id;
    const bool committed = transaction([&]() {
        DocumentObject object;
        object.object_id = new_id("obj-");
        object.type = ObjectType::kImage;
        object.resource_id = resource_id;
        object.anchor_paragraph_id = cursor_.position.paragraph_id;
        object.size = {width_twips, height_twips, false};
        object.wrap = wrap;
        objects_->objects.push_back(object);
        id = object.object_id;
        return true;
    });
    return committed ? id : std::nullopt;
}

std::optional<std::string> DocumentEditor::create_shape(ShapeType shape,
                                                         uint32_t width_twips,
                                                         uint32_t height_twips) {
    if (!objects_) return std::nullopt;
    std::optional<std::string> id;
    const bool committed = transaction([&]() {
        DocumentObject object;
        object.object_id = new_id("obj-");
        object.type = ObjectType::kShape;
        object.shape_type = shape;
        object.anchor_paragraph_id = cursor_.position.paragraph_id;
        object.size = {width_twips, height_twips, false};
        object.wrap = WrapMode::kSquare;
        objects_->objects.push_back(object);
        id = object.object_id;
        return true;
    });
    return committed ? id : std::nullopt;
}

bool DocumentEditor::move_object(const std::string& object_id, int32_t x_twips, int32_t y_twips) { return transaction([&](){auto*o=mutable_object(object_id);if(!o||o->locked)return false;o->position.x_twips=x_twips;o->position.y_twips=y_twips;return true;}); }
bool DocumentEditor::resize_object(const std::string& object_id, uint32_t width_twips, uint32_t height_twips) { return transaction([&](){auto*o=mutable_object(object_id);if(!o||o->locked)return false;o->size.width_twips=width_twips;o->size.height_twips=height_twips;return true;}); }
bool DocumentEditor::set_object_wrap(const std::string& object_id, WrapMode wrap) { return transaction([&](){auto*o=mutable_object(object_id);if(!o||o->locked)return false;o->wrap=wrap;return true;}); }
bool DocumentEditor::set_object_position(const std::string& object_id, const ObjectPosition& position) { return transaction([&](){auto*o=mutable_object(object_id);if(!o||o->locked)return false;o->position=position;return true;}); }
bool DocumentEditor::set_object_rotation(const std::string& object_id, int32_t rotation_tenths_degree) { return transaction([&](){auto*o=mutable_object(object_id);if(!o||o->locked)return false;o->position.rotation_tenths_degree=rotation_tenths_degree;return true;}); }
bool DocumentEditor::set_object_fill(const std::string& object_id, const std::optional<Color>& fill) { return transaction([&](){auto*o=mutable_object(object_id);if(!o||o->locked)return false;o->fill=fill;return true;}); }
bool DocumentEditor::set_object_line(const std::string& object_id, const std::optional<Color>& line, uint32_t width_eighth_pt) { return transaction([&](){auto*o=mutable_object(object_id);if(!o||o->locked)return false;o->line=line;o->line_width_eighth_pt=width_eighth_pt;return true;}); }
bool DocumentEditor::set_object_alt_text(const std::string& object_id, const std::optional<std::string>& alt_text) { return transaction([&](){auto*o=mutable_object(object_id);if(!o||o->locked)return false;o->alt_text=alt_text;return true;}); }
bool DocumentEditor::set_object_lock(const std::string& object_id, bool locked) { return transaction([&](){auto*o=mutable_object(object_id);if(!o)return false;o->locked=locked;return true;}); }
bool DocumentEditor::set_object_hidden(const std::string& object_id, bool hidden) { return transaction([&](){auto*o=mutable_object(object_id);if(!o)return false;o->hidden=hidden;return true;}); }
bool DocumentEditor::create_text_box(const std::string& text, uint32_t width_twips, uint32_t height_twips) {
    if (!objects_) return false;
    return transaction([&](){ DocumentObject o; o.object_id=new_id("obj-"); o.type=ObjectType::kTextBox; o.text=text; o.anchor_paragraph_id=cursor_.position.paragraph_id; o.size={width_twips,height_twips,false}; o.wrap=WrapMode::kSquare; objects_->objects.push_back(std::move(o)); return true; });
}
bool DocumentEditor::set_table_properties(const std::string& table_id, const TableProperties& properties) { return transaction([&](){auto*t=mutable_table(table_id);if(!t)return false;t->props=properties;return true;}); }
bool DocumentEditor::set_table_cell_format(const std::string& table_id, std::size_t row_index, std::size_t column_index, const std::optional<Shading>& shading, const std::optional<BorderSet>& borders, CellVerticalAlign vertical_align) { return transaction([&](){auto*c=mutable_cell(table_id,row_index,column_index);if(!c)return false;c->shading=shading;c->borders=borders;c->vertical_align=vertical_align;return true;}); }
bool DocumentEditor::set_table_cell_margins(const std::string& table_id, std::size_t row_index, std::size_t column_index, uint32_t top, uint32_t right, uint32_t bottom, uint32_t left) { return transaction([&](){auto*c=mutable_cell(table_id,row_index,column_index);if(!c)return false;c->margin_top_twips=top;c->margin_right_twips=right;c->margin_bottom_twips=bottom;c->margin_left_twips=left;return true;}); }
bool DocumentEditor::set_table_row_properties(const std::string& table_id, std::size_t row_index, bool cant_split, std::optional<uint32_t> height_twips, bool exact_height) { return transaction([&](){auto*t=mutable_table(table_id);if(!t||row_index>=t->rows.size())return false;auto&r=t->rows[row_index];r.cant_split=cant_split;r.height_twips=height_twips;r.exact_height=exact_height;return true;}); }
bool DocumentEditor::delete_object(const std::string& object_id) { return transaction([&](){if(!objects_)return false;auto it=std::find_if(objects_->objects.begin(),objects_->objects.end(),[&](const auto&o){return o.object_id==object_id;});if(it==objects_->objects.end()||it->locked)return false;objects_->objects.erase(it);return true;}); }

} // namespace idoc::editor
