// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/layout/layout_paginator.hpp"
#include "paginator_internal.hpp"

namespace idoc::layout {
using namespace detail;

namespace {

void layout_header_footer(const model::HeaderFooterContent& source,
                          const std::unordered_map<std::string, const model::Paragraph*>& by_id,
                          const resolve::StyleResolver& resolver,
                          const LineBreaker& breaker,
                          uint32_t available_width,
                          uint32_t x,
                          uint32_t& cursor,
                          uint32_t page,
                          uint32_t y_limit,
                          std::vector<PositionedLine>& output,
                          const std::string& section_id,
                          std::vector<std::string>& warnings) {
    for (const auto& ref : source.content) {
        if (ref.type != model::ContentType::kParagraph) {
            warnings.push_back("Header/footer table content is not yet laid out: " + ref.content_id);
            continue;
        }
        auto it = by_id.find(ref.content_id);
        if (it == by_id.end()) {
            warnings.push_back("Header/footer references missing paragraph: " + ref.content_id);
            continue;
        }
        const auto& p = *it->second;
        const auto pf = resolver.resolve_paragraph(p);
        auto lines = breaker.break_paragraph(p, pf, resolver, available_width);
        for (auto& line : lines) {
            if (cursor + line.height_twips > y_limit) {
                warnings.push_back("Header/footer content exceeded its reserved page region in section " + section_id);
                return;
            }
            PositionedLine pl;
            pl.paragraph_id = p.paragraph_id;
            pl.object_id = {pl.paragraph_id, FlowKind::Paragraph};
            pl.fragment_id = {pl.object_id, 0};
            pl.page = page;
            pl.column = 0;
            pl.x_twips = x;
            pl.y_twips = cursor;
            pl.line = std::move(line);
            cursor += pl.line.height_twips;
            output.push_back(std::move(pl));
        }
    }
}

} // namespace


DocumentLayoutResult LayoutPaginator::layout(const model::Sections& sections,
                                          const model::DocumentContent& content,
                                          const model::Tables& tables,
                                          const model::FootnotesEndnotes& notes,
                                          ParagraphLayoutCache* paragraph_cache,
                                          const model::DocumentObjects* objects) const {
    DocumentLayoutResult out;
    if (!resolver_ || !metrics_) {
        out.warnings.push_back("Layout engine has no resolver or text metrics backend.");
        return out;
    }

    std::unordered_map<std::string, const model::Paragraph*> by_id;
    by_id.reserve(content.paragraphs.size());
    for (const auto& p : content.paragraphs) by_id[p.paragraph_id] = &p;

    // A document with no explicit sections is treated as one default section.
    model::Section default_section;
    default_section.section_id = "default";
    default_section.page_setup.page_size = {kDefaultPageWidth, kDefaultPageHeight};
    default_section.page_setup.margins = {static_cast<int32_t>(kDefaultMargin),
                                          static_cast<int32_t>(kDefaultMargin),
                                          static_cast<int32_t>(kDefaultMargin),
                                          static_cast<int32_t>(kDefaultMargin), 0};
    const std::vector<const model::Section*> section_list = [&]() {
        std::vector<const model::Section*> v;
        if (sections.sections.empty()) v.push_back(&default_section);
        else for (const auto& s : sections.sections) v.push_back(&s);
        return v;
    }();

    uint32_t page_number = 0;

    for (std::size_t section_index = 0; section_index < section_list.size(); ++section_index) {
        const model::Section& section = *section_list[section_index];
        const auto size = model::effective_page_size(section.page_setup);
        const uint32_t page_width = size.width ? size.width : kDefaultPageWidth;
        const uint32_t page_height = size.height ? size.height : kDefaultPageHeight;

        const bool mirror = section.page_setup.mirror_margins;
        uint32_t margin_left = clamp_margin(section.page_setup.margins.left);
        uint32_t margin_right = clamp_margin(section.page_setup.margins.right);
        // In mirrored layouts the gutter belongs to the binding edge: right on
        // odd pages, left on even pages.  The actual side is recalculated when
        // a new page is created.
        const uint32_t margin_top = clamp_margin(section.page_setup.margins.top);
        const uint32_t margin_bottom = clamp_margin(section.page_setup.margins.bottom);

        const uint32_t horizontal_margins = margin_left + margin_right;
        const uint32_t vertical_margins = margin_top + margin_bottom;
        const uint32_t body_width = page_width > horizontal_margins ? page_width - horizontal_margins : 1;
        const uint32_t body_height = page_height > vertical_margins ? page_height - vertical_margins : kMinimumContentHeight;

        model::ColumnLayout columns = section.page_setup.columns;
        columns.count = std::max<uint32_t>(1, columns.count);
        const uint32_t total_spacing = columns.spacing * (columns.count > 0 ? columns.count - 1 : 0);
        const uint32_t usable_columns_width = body_width > total_spacing ? body_width - total_spacing : 1;
        const uint32_t base_column_width = std::max<uint32_t>(1, usable_columns_width / columns.count);

        // Sections remain independently paginated, but page-number restarts are
        // now honoured.  A future section-start mode can be added without
        // changing the page geometry contract because section_page_number is
        // explicitly separate from the document-global page number.
        uint32_t section_page_number = section.page_number_restart && section.page_number_restart->restart
            ? section.page_number_restart->start_at.value_or(1u) : 1u;
        auto effective_margins = [&](uint32_t spn) {
            model::Margins m = section.page_setup.margins;
            if (mirror) {
                const bool odd = (spn % 2u) != 0u;
                if (odd) m.right += static_cast<int32_t>(m.gutter);
                else m.left += static_cast<int32_t>(m.gutter);
                m.gutter = 0;
            } else {
                m.left += static_cast<int32_t>(m.gutter);
                m.gutter = 0;
            }
            return m;
        };
        const model::Margins initial_margins = effective_margins(section_page_number);
        margin_left = clamp_margin(initial_margins.left);
        margin_right = clamp_margin(initial_margins.right);
        const uint32_t initial_horizontal_margins = margin_left + margin_right;
        const uint32_t initial_body_width = page_width > initial_horizontal_margins ? page_width - initial_horizontal_margins : 1;
        (void)initial_body_width;
        ++page_number;
        PageLayout current;
        current.page_number = page_number;
        current.section_page_number = section_page_number;
        current.section_id = section.section_id;
        current.width_twips = page_width;
        current.height_twips = page_height;
        current.margins = initial_margins;
        current.columns = columns;

        auto make_page = [&]() {
            current = PageLayout{};
            current.page_number = ++page_number;
            ++section_page_number;
            current.section_page_number = section_page_number;
            current.section_id = section.section_id;
            current.width_twips = page_width;
            current.height_twips = page_height;
            current.margins = effective_margins(section_page_number);
            current.columns = columns;
        };

        // The header/footer band is reserved only when the section actually has a header/footer.
        // Reserving it unconditionally pushed the first body line of every plain document half a
        // margin below the top margin (1.5" instead of 1" with default margins).
        const auto has_any = [](const model::HeaderFooterSet& set) {
            return static_cast<bool>(set.default_) || static_cast<bool>(set.first) || static_cast<bool>(set.even);
        };
        const uint32_t header_height = has_any(section.headers) ? margin_top / 2 : 0u;
        const uint32_t footer_height = has_any(section.footers) ? margin_bottom / 2 : 0u;
        const uint32_t body_top = margin_top + header_height;
        const uint32_t body_bottom = page_height > margin_bottom + footer_height
                                         ? page_height - margin_bottom - footer_height
                                         : page_height;
        const uint32_t flow_height = body_bottom > body_top ? body_bottom - body_top : body_height;

        const LineBreaker breaker(*metrics_, options_);
        auto break_cached = [&](const model::Paragraph& paragraph,
                                const auto& paragraph_format,
                                uint32_t width) -> std::vector<LineBox> {
            // Track 2.3: tighten and shift lines for floats anchored to this paragraph.
            LineWidthFn width_fn;
            LineOffsetFn offset_fn;
            const LineWidthFn* width_ptr = nullptr;
            const LineOffsetFn* offset_ptr = nullptr;
            uint64_t excl_hash = 0;
            if (objects) {
                std::vector<ExclusionRect> local;
                for (const auto& obj : objects->objects) {
                    if (obj.hidden) continue;
                    if (obj.anchor_paragraph_id != paragraph.paragraph_id) continue;
                    if (!wrap_excludes_text(obj.wrap)) continue;
                    // Content-relative placement: offsets from column origin / first line top.
                    local.push_back(place_object_at_anchor(obj, 0, 0));
                }
                if (!local.empty()) {
                    excl_hash = 0xC0FFEEu;
                    auto mix_ex = [&](uint64_t v) { excl_hash ^= v + 0x9e3779b97f4a7c15ull + (excl_hash << 6) + (excl_hash >> 2); };
                    for (const auto& r : local) {
                        mix_ex(static_cast<uint32_t>(r.x));
                        mix_ex(static_cast<uint32_t>(r.y));
                        mix_ex(static_cast<uint32_t>(r.width));
                        mix_ex(static_cast<uint32_t>(r.height));
                        mix_ex(static_cast<uint64_t>(r.wrap));
                    }
                    offset_fn = make_exclusion_offset_fn(static_cast<int32_t>(width), local);
                    width_fn = make_exclusion_width_fn(static_cast<int32_t>(width), std::move(local));
                    width_ptr = &width_fn;
                    offset_ptr = &offset_fn;
                }
            }
            const uint64_t context_key = paragraph_layout_context_key(paragraph_format, options_) ^ excl_hash;
            if (paragraph_cache) {
                if (auto cached = paragraph_cache->get(paragraph, width, context_key)) return *cached;
            }
            auto lines = breaker.break_paragraph(paragraph, paragraph_format, *resolver_, width, width_ptr, offset_ptr);
            if (paragraph_cache) paragraph_cache->put(paragraph, width, lines, context_key);
            return lines;
        };

        struct MeasuredNote {
            model::NoteKind kind = model::NoteKind::kFootnote;
            const model::Note* note = nullptr;
            std::vector<PositionedLine> lines;
            uint32_t height = 0;
        };
        std::unordered_map<std::string, MeasuredNote> measured_footnotes;
        std::unordered_map<std::string, MeasuredNote> measured_endnotes;
        auto measure_note_set = [&](const std::vector<model::Note>& source, model::NoteKind kind,
                                    std::unordered_map<std::string, MeasuredNote>& target) {
            for (const auto& note : source) {
                MeasuredNote mn; mn.kind = kind; mn.note = &note;
                uint32_t cursor_y = 0;
                for (const auto& ref : note.content) {
                    if (ref.type != model::ContentType::kParagraph) {
                        out.warnings.push_back((kind == model::NoteKind::kFootnote ? "Footnote" : "Endnote") +
                                               std::string(" contains unsupported table content in note ") + note.note_id);
                        continue;
                    }
                    auto it = by_id.find(ref.content_id);
                    if (it == by_id.end()) {
                        out.warnings.push_back("Note references missing paragraph: " + ref.content_id);
                        continue;
                    }
                    const auto pf = resolver_->resolve_paragraph(*it->second);
                    auto lines = break_cached(*it->second, pf, body_width);
                    for (auto& line : lines) {
                        PositionedLine pl;
                        pl.paragraph_id = it->second->paragraph_id;
                        pl.page = 1; pl.column = 0; pl.x_twips = 0; pl.y_twips = cursor_y;
                        pl.line = std::move(line);
                        cursor_y += pl.line.height_twips;
                        mn.lines.push_back(std::move(pl));
                    }
                }
                mn.height = cursor_y;
                target[note.note_id] = std::move(mn);
            }
        };
        std::vector<const model::Paragraph*> paragraphs;
        if (!section.content.empty()) {
            for (const auto& ref : section.content) {
                if (ref.type != model::ContentType::kParagraph) continue;
                auto it = by_id.find(ref.content_id);
                if (it == by_id.end()) { out.warnings.push_back("Section references missing paragraph: " + ref.content_id); continue; }
                paragraphs.push_back(it->second);
            }
        } else {
            paragraphs.reserve(content.paragraphs.size());
            for (const auto& p : content.paragraphs) paragraphs.push_back(&p);
        }
        std::vector<ParagraphLayout> layouts;
        layouts.reserve(paragraphs.size());
        for (const auto* p : paragraphs) {
            const auto pf = resolver_->resolve_paragraph(*p);
            ParagraphLayout pl;
            pl.paragraph = p;
            pl.lines = break_cached(*p, pf, base_column_width);
            pl.keep_with_next = pf.keep_with_next;
            pl.keep_lines_together = pf.keep_lines_together;
            pl.page_break_before = pf.page_break_before;
            pl.widow_lines = std::max<uint32_t>(1, pf.widow_lines);
            pl.orphan_lines = std::max<uint32_t>(1, pf.orphan_lines);
            for (const auto& line : pl.lines) for (const auto& atom : line.atoms)
                if (atom.is_note_marker && !atom.note_id.empty() && atom.note_kind)
                    pl.note_refs.emplace_back(*atom.note_kind, atom.note_id);
            std::sort(pl.note_refs.begin(), pl.note_refs.end(), [](const auto& a, const auto& b) {
                return std::tie(a.first, a.second) < std::tie(b.first, b.second);
            });
            pl.note_refs.erase(std::unique(pl.note_refs.begin(), pl.note_refs.end()), pl.note_refs.end());
            pl.before = spacing_before(pf);
            pl.after = spacing_after(pf);
            for (const auto& line : pl.lines) pl.height += line.height_twips;
            pl.height += pl.before + pl.after;
            layouts.push_back(std::move(pl));
        }

        measure_note_set(notes.footnotes, model::NoteKind::kFootnote, measured_footnotes);
        measure_note_set(notes.endnotes, model::NoteKind::kEndnote, measured_endnotes);
        // Header/footer are repeated on every generated page. They are kept in
        // their own vectors so the main flow never accidentally consumes their
        // vertical space as body paragraphs.
        auto decorate_page = [&]() {
            const auto add_header = [&](const std::optional<model::HeaderFooterContent>& source) {
                if (!source) return;
                uint32_t cursor = margin_top;
                const uint32_t limit = body_top;
                layout_header_footer(*source, by_id, *resolver_, breaker, body_width, margin_left,
                                     cursor, current.page_number, limit, current.header_lines,
                                     section.section_id, out.warnings);
            };
            const auto add_footer = [&](const std::optional<model::HeaderFooterContent>& source) {
                if (!source) return;
                uint32_t cursor = body_bottom;
                std::vector<PositionedLine> temp;
                // Lay out bottom-up using measured heights, then restore top-down order.
                for (const auto& ref : source->content) {
                    if (ref.type != model::ContentType::kParagraph) continue;
                    auto it = by_id.find(ref.content_id);
                    if (it == by_id.end()) continue;
                    const auto pf = resolver_->resolve_paragraph(*it->second);
                    auto lines = break_cached(*it->second, pf, body_width);
                    for (auto rit = lines.rbegin(); rit != lines.rend(); ++rit) {
                        if (cursor < margin_top + footer_height + rit->height_twips) {
                            out.warnings.push_back("Footer content exceeded its reserved page region in section " + section.section_id);
                            return;
                        }
                        cursor -= rit->height_twips;
                        PositionedLine pl;
                        pl.paragraph_id = it->second->paragraph_id;
                        pl.page = current.page_number;
                        pl.column = 0;
                        pl.x_twips = margin_left;
                        pl.y_twips = cursor;
                        pl.line = *rit;
                        temp.push_back(std::move(pl));
                    }
                }
                std::reverse(temp.begin(), temp.end());
                current.footer_lines = std::move(temp);
            };

            const bool first = current.section_page_number == 1;
            const bool even = (current.section_page_number % 2u) == 0u;
            const auto& headers = (first && section.page_setup.different_first_page && section.headers.first)
                                      ? section.headers.first
                                      : (even && section.page_setup.different_odd_even && section.headers.even)
                                            ? section.headers.even
                                            : section.headers.default_;
            const auto& footers = (first && section.page_setup.different_first_page && section.footers.first)
                                      ? section.footers.first
                                      : (even && section.page_setup.different_odd_even && section.footers.even)
                                            ? section.footers.even
                                            : section.footers.default_;
            add_header(headers);
            add_footer(footers);
        };

        decorate_page();

        uint32_t column = 0;
        uint32_t y = body_top;
        uint32_t column_x = margin_left;
        uint32_t current_note_reserve = 0;
        std::unordered_set<std::string> reserved_note_ids;
        uint32_t column_bottom = body_bottom;
        uint32_t content_height = 0;
        bool page_has_body = false;
        auto note_reserve_for = [&](const ParagraphLayout& pl) -> uint32_t {
            std::unordered_set<std::string> ids = reserved_note_ids;
            for (const auto& ref : pl.note_refs) if (ref.first == model::NoteKind::kFootnote) ids.insert(ref.second);
            if (ids.empty()) return 0;
            uint64_t total = 120;
            for (const auto& id : ids) { auto it=measured_footnotes.find(id); if (it!=measured_footnotes.end()) total += it->second.height; }
            if (pl.lines.empty()) return static_cast<uint32_t>(std::min<uint64_t>(total, flow_height));
            const uint32_t body_minimum = pl.lines.front().height_twips;
            const uint32_t maximum_reserve = flow_height > body_minimum ? flow_height - body_minimum : 0;
            return static_cast<uint32_t>(std::min<uint64_t>(total, maximum_reserve));
        };
        auto reserve_notes_for = [&](const ParagraphLayout& pl) -> bool {
            const uint32_t needed = note_reserve_for(pl);
            if (needed <= current_note_reserve) {
                for (const auto& ref : pl.note_refs) if (ref.first == model::NoteKind::kFootnote) reserved_note_ids.insert(ref.second);
                return true;
            }
            if (page_has_body && y > body_bottom - needed) return false;
            current_note_reserve = needed;
            column_bottom = body_bottom > current_note_reserve ? body_bottom - current_note_reserve : body_top + 1;
            for (const auto& ref : pl.note_refs) if (ref.first == model::NoteKind::kFootnote) reserved_note_ids.insert(ref.second);
            return true;
        };

        auto start_new_page = [&]() {
            // Apply vertical alignment to the page that is about to be closed.
            if (section.page_setup.vertical_alignment != model::VerticalAlignment::kTop && page_has_body && content_height < flow_height) {
                const uint32_t free = flow_height - content_height;
                const uint32_t shift = section.page_setup.vertical_alignment == model::VerticalAlignment::kCenter
                                           ? free / 2
                                           : free;
                for (auto& l : current.lines) l.y_twips += shift;
                for (auto& l : current.header_lines) l.y_twips += shift;
                for (auto& l : current.footer_lines) l.y_twips += shift;
                for (auto& t : current.tables) {
                    t.y_twips += shift;
                    for (auto& r : t.rows) {
                        r.y_twips += shift;
                        for (auto& c : r.cells) {
                            c.y_twips += shift;
                            for (auto& l : c.lines) l.y_twips += shift;
                        }
                    }
                }
            }
            out.pages.push_back(std::move(current));
            make_page();
            margin_left = clamp_margin(current.margins.left);
            margin_right = clamp_margin(current.margins.right);
            decorate_page();
            column = 0;
            y = body_top;
            column_x = margin_left;
            current_note_reserve = 0;
            reserved_note_ids.clear();
            column_bottom = body_bottom;
            content_height = 0;
            page_has_body = false;
        };

        auto advance_column = [&]() -> bool {
            if (column + 1 < columns.count) {
                ++column;
                column_x = margin_left + column * (base_column_width + columns.spacing);
                y = body_top;
                content_height = 0;
                page_has_body = false;
                return true;
            }
            start_new_page();
            return true;
        };

        auto table_lookup = [&](const std::string& id) -> const model::Table* {
            auto it = std::find_if(tables.tables.begin(), tables.tables.end(), [&](const auto& t) { return t.table_id == id; });
            return it == tables.tables.end() ? nullptr : &*it;
        };

        auto emit_table = [&](const model::Table& table) {
            const auto measured = measure_table(table, content, tables, *resolver_, breaker, base_column_width, out.warnings);
            const uint32_t table_x = [&]() {
                const uint32_t available = base_column_width;
                uint32_t offset = 0;
                switch (table.props.alignment) {
                    case model::Alignment::kRight:
                        offset = available > measured.width ? available - measured.width : 0;
                        break;
                    case model::Alignment::kCenter:
                        offset = available > measured.width ? (available - measured.width) / 2 : 0;
                        break;
                    default:
                        break;
                }
                const int64_t indented = static_cast<int64_t>(offset) + table.props.indent_twips;
                return column_x + static_cast<uint32_t>(std::max<int64_t>(0, std::min<int64_t>(available, indented)));
            }();

            if (measured.rows.empty()) return;

            std::size_t row_index = 0;
            uint32_t fragment_index = 0;
            bool continued = false;
            std::vector<std::size_t> split_cursors;

            auto header_count = [&]() -> std::size_t {
                if (!table.props.repeat_header_rows) return 0;
                std::size_t n = 0;
                while (n < measured.rows.size() && measured.rows[n].row && measured.rows[n].row->is_header_row) ++n;
                return n;
            };

            // Wave 22: nested_split_cursors is a recursive cursor tree.
            std::vector<std::vector<TableFragmentCursor>> nested_split_cursors;
            auto ensure_nested_cursors = [&](const TableRowMeasure& row) {
                if (nested_split_cursors.size() != row.cells.size()) {
                    nested_split_cursors.resize(row.cells.size());
                    for (std::size_t ci = 0; ci < row.cells.size(); ++ci) {
                        nested_split_cursors[ci].resize(row.cells[ci].nested_tables.size());
                    }
                }
            };
            auto append_row = [&](TableLayout& fragment, const TableRowMeasure& row,
                                  uint32_t row_y, uint32_t row_height,
                                  const std::vector<std::size_t>* cursors,
                                  const std::vector<std::size_t>* counts,
                                  bool continuation_row,
                                  std::vector<std::vector<TableFragmentCursor>>* nested_cursors = nullptr,
                                  bool* nested_pending_out = nullptr) {
                TableRowLayout out_row;
                out_row.row_id = row.row ? row.row->row_id : std::string{};
                out_row.object_id = {out_row.row_id, FlowKind::TableRow};
                out_row.fragment_id = {out_row.object_id, fragment.fragment_index};
                out_row.y_twips = row_y;
                out_row.height_twips = row_height;
                out_row.header = row.row && row.row->is_header_row;
                out_row.continuation = continuation_row;
                bool nested_pending = false;
                for (const auto& cell : row.cells) {
                    TableCellLayout out_cell;
                    out_cell.cell_id = cell.cell ? cell.cell->cell_id : std::string{};
                    out_cell.object_id = {out_cell.cell_id, FlowKind::TableCell};
                    out_cell.fragment_id = {out_cell.object_id, fragment.fragment_index};
                    out_cell.x_twips = table_x + sum_widths(measured.column_widths, 0, cell.col);
                    out_cell.width_twips = std::max<uint32_t>(1, sum_widths(measured.column_widths, cell.col, cell.col_span));
                    out_cell.y_twips = row_y;
                    out_cell.height_twips = row_height;
                    if (cell.row_span > 1) {
                        out_cell.height_twips = 0;
                        for (std::size_t rr = cell.row; rr < std::min(measured.rows.size(), cell.row + cell.row_span); ++rr)
                            out_cell.height_twips += measured.rows[rr].height;
                    }
                    out_cell.vertical_align = cell.cell ? cell.cell->vertical_align : model::CellVerticalAlign::kTop;
                    if (cell.cell) {
                        if (cell.cell->shading) out_cell.shading = cell.cell->shading->fill;
                        else if (cell.cell->shading_color) out_cell.shading = cell.cell->shading_color;
                        else if (table.props.default_shading) out_cell.shading = table.props.default_shading->fill;
                        else if (table.props.shading_color) out_cell.shading = table.props.shading_color;
                        if (cell.cell->borders) out_cell.borders = cell.cell->borders;
                        else if (table.props.borders) out_cell.borders = table.props.borders;
                    }
                    const std::size_t cursor = cursors ? (*cursors)[&cell - row.cells.data()] : 0;
                    uint32_t content_height = 0;
                    for (std::size_t li = cursor; li < cell.lines.size(); ++li) content_height += cell.lines[li].height_twips;
                    uint32_t inner_top = cell.cell ? cell.cell->margin_top_twips + table.props.cell_margin_top_twips : 0;
                    const uint32_t inner_bottom = cell.cell ? cell.cell->margin_bottom_twips + table.props.cell_margin_bottom_twips : 0;
                    const uint32_t free = out_cell.height_twips > inner_top + inner_bottom + content_height
                        ? out_cell.height_twips - inner_top - inner_bottom - content_height : 0;
                    if (out_cell.vertical_align == model::CellVerticalAlign::kCenter) inner_top += free / 2;
                    else if (out_cell.vertical_align == model::CellVerticalAlign::kBottom) inner_top += free;
                    uint32_t ly = row_y + inner_top;
                    const std::size_t cell_index = static_cast<std::size_t>(&cell - row.cells.data());
                    const std::size_t count = counts ? (*counts)[cell_index] : (cell.lines.size() - cursor);
                    const std::size_t take_end = std::min(cell.lines.size(), cursor + count);
                    for (std::size_t li = cursor; li < take_end; ++li) {
                        auto line = cell.lines[li];
                        // Cell padding: lines start after the left padding and are aligned within the padded width.
                        const uint32_t pad_left = cell.cell ? cell.cell->margin_left_twips + table.props.cell_margin_left_twips : 0;
                        const uint32_t pad_right = cell.cell ? cell.cell->margin_right_twips + table.props.cell_margin_right_twips : 0;
                        line.available_width_twips = out_cell.width_twips > pad_left + pad_right ? out_cell.width_twips - pad_left - pad_right : 1;
                        PositionedLine pl;
                        pl.paragraph_id = line.paragraph_id;
                        pl.object_id = {pl.paragraph_id, FlowKind::Paragraph};
                        pl.fragment_id = {pl.object_id, 0};
                        pl.page = current.page_number;
                        pl.column = column;
                        pl.x_twips = table_x + sum_widths(measured.column_widths, 0, cell.col) + pad_left;
                        pl.y_twips = ly;
                        pl.line = std::move(line);
                        out_cell.lines.push_back(std::move(pl));
                        ly += out_cell.lines.back().line.height_twips;
                    }
                    // Track 3.3 — nested tables: emit only rows that fit in the remaining column band.
                    {
                        const uint32_t cell_index = static_cast<std::size_t>(&cell - row.cells.data());
                        for (std::size_t ni = 0; ni < cell.nested_tables.size(); ++ni) {
                            const auto& nested = cell.nested_tables[ni];
                            if (!nested) continue;
                            TableFragmentCursor* nested_cursor = nullptr;
                            if (nested_cursors && cell_index < nested_cursors->size()) {
                                auto& cell_cursors = (*nested_cursors)[cell_index];
                                if (cell_cursors.size() != cell.nested_tables.size())
                                    cell_cursors.resize(cell.nested_tables.size());
                                nested_cursor = &cell_cursors[ni];
                            }
                            TableFragmentCursor local_cursor;
                            if (!nested_cursor) nested_cursor = &local_cursor;
                            const uint32_t band_bottom = column_bottom > 0 ? column_bottom
                                : std::numeric_limits<uint32_t>::max();
                            auto em = emit_measured_table_fragment(
                                *nested, *nested_cursor, out_cell.x_twips, ly, band_bottom,
                                current.page_number, column, current.tables,
                                static_cast<uint16_t>(fragment.nesting_depth + 1));
                            ly += std::max<uint32_t>(1, em.height_used);
                            nested_pending = nested_pending || em.continues;
                        }
                    }
                    out_row.cells.push_back(std::move(out_cell));
                }
                fragment.rows.push_back(std::move(out_row));
                if (nested_pending_out) *nested_pending_out = *nested_pending_out || nested_pending;
            };

            while (row_index < measured.rows.size()) {
                const std::size_t repeated_headers = continued ? header_count() : 0;
                const uint32_t remaining = y < column_bottom ? column_bottom - y : 0;
                uint32_t header_height = 0;
                for (std::size_t h = 0; h < repeated_headers; ++h) header_height += measured.rows[h].height;
                if (continued && repeated_headers && header_height > remaining && page_has_body) {
                    advance_column();
                    continue;
                }

                TableLayout fragment;
                fragment.table_id = table.table_id;
                fragment.x_twips = table_x;
                fragment.y_twips = y;
                fragment.width_twips = measured.width;
                fragment.fragment_index = fragment_index++;
                fragment.object_id = {fragment.table_id, FlowKind::Table};
                fragment.nesting_depth = 0;
                fragment.fragment_id = {fragment.object_id, fragment.fragment_index};
                fragment.continued_from_previous = continued;

                if (repeated_headers) {
                    for (std::size_t h = 0; h < repeated_headers; ++h) {
                        bool nested_pending_from_headers = false;
                        append_row(fragment, measured.rows[h], y, measured.rows[h].height, nullptr, nullptr, true, &nested_split_cursors, &nested_pending_from_headers);
                        y += measured.rows[h].height;
                        page_has_body = true;
                    }
                }

                if (row_index >= measured.rows.size()) break;
                auto& row = measured.rows[row_index];
                const uint32_t remaining_row = y < column_bottom ? column_bottom - y : 0;
                if (row.height <= remaining_row || (!page_has_body && row.height <= flow_height)) {
                    if (row.height > remaining_row && page_has_body) {
                        current.tables.push_back(std::move(fragment));
                        advance_column();
                        continued = true;
                        continue;
                    }
                    ensure_nested_cursors(row);
                    bool nested_pending_from_row = false;
                    append_row(fragment, row, y, row.height, nullptr, nullptr, false, &nested_split_cursors, &nested_pending_from_row);
                    y += row.height;
                    content_height = std::max(content_height, y - body_top);
                    page_has_body = true;
                    // If nested tables still have rows, treat as split continuation.
                    bool nested_pending = nested_pending_from_row;
                    for (std::size_t ci = 0; ci < row.cells.size() && ci < nested_split_cursors.size() && !nested_pending; ++ci) {
                        for (std::size_t ni = 0; ni < row.cells[ci].nested_tables.size(); ++ni) {
                            if (!row.cells[ci].nested_tables[ni]) continue;
                            const std::size_t cur = ni < nested_split_cursors[ci].size()
                                ? nested_split_cursors[ci][ni].next_row : 0;
                            if (cur < row.cells[ci].nested_tables[ni]->rows.size()) nested_pending = true;
                        }
                    }
                    if (nested_pending) {
                        fragment.height_twips = y - fragment.y_twips;
                        fragment.continues_after = true;
                        fragment.continuation = std::make_shared<LayoutContinuation>();
                        fragment.continuation->kind = FlowKind::Table;
                        fragment.continuation->object = fragment.object_id;
                        fragment.continuation->fragment_index = fragment.fragment_index;
                        fragment.continuation->next_index = row_index;
                        current.tables.push_back(std::move(fragment));
                        advance_column();
                        continued = true;
                        // Keep row_index — resume same outer row for remaining nested rows.
                        if (split_cursors.size() != row.cells.size())
                            split_cursors.assign(row.cells.size(), 0);
                        for (std::size_t ci = 0; ci < row.cells.size(); ++ci)
                            split_cursors[ci] = row.cells[ci].lines.size(); // lines done
                        continue;
                    }
                    ++row_index;
                    nested_split_cursors.clear();
                    fragment.height_twips = y - fragment.y_twips;
                    fragment.continues_after = row_index < measured.rows.size();
                    if (fragment.continues_after) {
                        fragment.continuation = std::make_shared<LayoutContinuation>();
                        fragment.continuation->kind = FlowKind::Table;
                        fragment.continuation->object = fragment.object_id;
                        fragment.continuation->fragment_index = fragment.fragment_index;
                        fragment.continuation->next_index = row_index;
                    }
                    current.tables.push_back(std::move(fragment));
                    continued = false;
                    continue;
                }

                // A row that cannot fit is split when permitted. Rows with
                // explicit cantSplit or row spans are moved intact to the next
                // column/page because splitting their grid geometry would be
                // ambiguous.
                if (row.row && (row.row->cant_split || row.has_row_span)) {
                    fragment.continues_after = true;
                    fragment.continuation = std::make_shared<LayoutContinuation>();
                    fragment.continuation->kind = FlowKind::Table;
                    fragment.continuation->object = fragment.object_id;
                    fragment.continuation->fragment_index = fragment.fragment_index;
                    fragment.continuation->next_index = row_index;
                    current.tables.push_back(std::move(fragment));
                    advance_column();
                    continued = true;
                    continue;
                }

                uint32_t budget = remaining_row;
                if (budget == 0) {
                    fragment.continues_after = true;
                    fragment.continuation = std::make_shared<LayoutContinuation>();
                    fragment.continuation->kind = FlowKind::Table;
                    fragment.continuation->object = fragment.object_id;
                    fragment.continuation->fragment_index = fragment.fragment_index;
                    fragment.continuation->next_index = row_index;
                    current.tables.push_back(std::move(fragment));
                    advance_column();
                    continued = true;
                    continue;
                }
                if (split_cursors.size() != row.cells.size()) split_cursors.assign(row.cells.size(), 0);
                std::vector<std::size_t> take(row.cells.size(), 0);
                uint32_t split_height = 1;
                for (std::size_t ci = 0; ci < row.cells.size(); ++ci) {
                    const auto& cell = row.cells[ci];
                    uint32_t margins = cell.cell ? cell.cell->margin_top_twips + cell.cell->margin_bottom_twips +
                        table.props.cell_margin_top_twips + table.props.cell_margin_bottom_twips : 0;
                    uint32_t used = margins;
                    while (split_cursors[ci] + take[ci] < cell.lines.size()) {
                        const uint32_t lh = cell.lines[split_cursors[ci] + take[ci]].height_twips;
                        if (used + lh > budget && take[ci] > 0) break;
                        if (used + lh > budget && take[ci] == 0) { take[ci] = 1; used += lh; break; }
                        used += lh; ++take[ci];
                    }
                    split_height = std::max(split_height, used);
                }
                split_height = std::min(split_height, budget);
                ensure_nested_cursors(row);
                bool nested_pending_from_split = false;
                append_row(fragment, row, y, split_height, &split_cursors, &take, split_cursors[0] != 0, &nested_split_cursors, &nested_pending_from_split);
                y += split_height;
                content_height = std::max(content_height, y - body_top);
                page_has_body = true;
                for (std::size_t ci = 0; ci < row.cells.size(); ++ci) split_cursors[ci] += take[ci];
                bool done = !nested_pending_from_split;
                if (done) for (std::size_t ci = 0; ci < row.cells.size(); ++ci) {
                    if (split_cursors[ci] < row.cells[ci].lines.size()) { done = false; break; }
                    // Track 3.3: nested tables may still have remaining rows.
                    if (ci < nested_split_cursors.size()) {
                        for (std::size_t ni = 0; ni < row.cells[ci].nested_tables.size(); ++ni) {
                            if (!row.cells[ci].nested_tables[ni]) continue;
                            const std::size_t cur = ni < nested_split_cursors[ci].size()
                                ? nested_split_cursors[ci][ni].next_row : 0;
                            if (cur < row.cells[ci].nested_tables[ni]->rows.size()) {
                                done = false;
                                break;
                            }
                        }
                        if (!done) break;
                    }
                }
                fragment.height_twips = y - fragment.y_twips;
                fragment.continues_after = !done;
                current.tables.push_back(std::move(fragment));
                if (done) { ++row_index; split_cursors.clear(); nested_split_cursors.clear(); continued = false; }
                else { advance_column(); continued = true; }
            }
        };

        // The canonical section content order is the flow order.  Paragraph
        // pagination is line-aware and applies keep-with-next, keep-together,
        // widow/orphan constraints and explicit page breaks before committing
        // lines to a page/column.
        auto emit_paragraph = [&](ParagraphLayout& pl) {
            if (pl.page_break_before && page_has_body) start_new_page();
            if (!reserve_notes_for(pl) && page_has_body) {
                start_new_page();
                reserve_notes_for(pl);
            }

            const uint32_t before = pl.before;
            const uint32_t after = pl.after;
            const uint32_t total = pl.height;
            const uint32_t available_now = y < column_bottom ? column_bottom - y : 0;
            if (pl.lines.empty()) {
                if (before + after > available_now && page_has_body) start_new_page();
                y += before + after;
                return;
            }

            // A keep-with-next chain is treated as one pagination unit whenever
            // the entire chain fits on a page.  This prevents headings from
            // being stranded at the bottom of a page.
            if (pl.keep_with_next && page_has_body) {
                // The caller handles the chain preflight; this branch only
                // prevents a heading from consuming the last tiny fragment.
                const uint32_t first_line_need = before + pl.lines.front().height_twips;
                if (available_now < first_line_need + pl.lines.front().height_twips) {
                    start_new_page();
                }
            }

            const uint32_t page_capacity = flow_height;
            const bool fits_whole_page = total <= page_capacity;
            if ((pl.keep_lines_together && fits_whole_page) ||
                (pl.lines.size() > 1 && before + total > available_now && fits_whole_page)) {
                if (page_has_body && before + total > available_now) start_new_page();
            }

            y += before;
            std::size_t index = 0;
            const std::size_t n = pl.lines.size();
            bool first_fragment = true;
            while (index < n) {
                if (y >= column_bottom && page_has_body) {
                    advance_column();
                    y += 0;
                    first_fragment = false;
                }
                const uint32_t remaining = y < column_bottom ? column_bottom - y : 0;
                std::size_t take = 0;
                uint32_t used = 0;
                while (index + take < n) {
                    const uint32_t h = pl.lines[index + take].height_twips;
                    if (used + h > remaining && take > 0) break;
                    if (used + h > remaining && take == 0) break;
                    used += h;
                    ++take;
                }

                if (take == 0) {
                    if (page_has_body) { advance_column(); first_fragment = false; continue; }
                    // An indivisible line taller than the usable page is still
                    // emitted rather than dropped; this is the only legal
                    // overflow case for an oversized line/object.
                    take = 1;
                    used = pl.lines[index].height_twips;
                }

                const std::size_t remaining_lines = n - index;
                const bool can_split = !pl.keep_lines_together || n > 1;
                if (can_split && remaining_lines > take) {
                    // Orphan rule: don't leave too few lines at the bottom.
                    if (take < pl.orphan_lines) {
                        if (page_has_body) { advance_column(); first_fragment = false; continue; }
                    }
                    // Widow rule: don't push too few lines to the next column.
                    const std::size_t next_lines = remaining_lines - take;
                    if (next_lines < pl.widow_lines && take > pl.widow_lines) {
                        std::size_t desired = remaining_lines - pl.widow_lines;
                        if (desired >= pl.orphan_lines && desired > 0) {
                            take = desired;
                            used = 0;
                            for (std::size_t k = 0; k < take; ++k) used += pl.lines[index + k].height_twips;
                        }
                    }
                }

                for (std::size_t k = 0; k < take; ++k) {
                    auto line = std::move(pl.lines[index + k]);
                    line.available_width_twips = base_column_width;
                    PositionedLine positioned;
                    positioned.paragraph_id = pl.paragraph->paragraph_id;
                    positioned.page = current.page_number;
                    positioned.column = column;
                    positioned.x_twips = column_x;
                    positioned.y_twips = y;
                    positioned.line = std::move(line);
                    current.lines.push_back(std::move(positioned));
                    y += current.lines.back().line.height_twips;
                    content_height = std::max(content_height, y - body_top);
                    page_has_body = true;
                }
                index += take;
                if (index < n) {
                    advance_column();
                    first_fragment = false;
                }
            }
            (void)first_fragment;
            y += after;
        };

        auto paragraph_index_for_ref = [&](const model::ContentRef& ref) -> ParagraphLayout* {
            if (ref.type != model::ContentType::kParagraph) return nullptr;
            auto it = std::find_if(layouts.begin(), layouts.end(), [&](const auto& pl) {
                return pl.paragraph && pl.paragraph->paragraph_id == ref.content_id;
            });
            return it == layouts.end() ? nullptr : &*it;
        };

        auto emit_flow = [&](const std::vector<model::ContentRef>& refs) {
            for (std::size_t ri = 0; ri < refs.size(); ++ri) {
                const auto& ref = refs[ri];
                if (ref.type == model::ContentType::kTable) {
                    const auto* table = table_lookup(ref.content_id);
                    if (!table) { out.warnings.push_back("Section references missing table: " + ref.content_id); continue; }
                    emit_table(*table);
                    continue;
                }
                ParagraphLayout* pl = paragraph_index_for_ref(ref);
                if (!pl) { out.warnings.push_back("Section references missing paragraph: " + ref.content_id); continue; }

                // Preflight keep-with-next chains.  If the chain fits on one
                // page but not in the remaining space, move the whole chain.
                if (pl->keep_with_next && page_has_body) {
                    uint32_t chain_height = pl->height;
                    std::size_t j = ri;
                    while (j + 1 < refs.size()) {
                        ParagraphLayout* next = paragraph_index_for_ref(refs[j + 1]);
                        if (!next || refs[j + 1].type != model::ContentType::kParagraph) break;
                        chain_height += next->height;
                        ++j;
                        if (!next->keep_with_next) break;
                    }
                    const uint32_t rem = y < column_bottom ? column_bottom - y : 0;
                    if (chain_height <= flow_height && chain_height > rem) start_new_page();
                }
                emit_paragraph(*pl);
            }
        };

        if (!section.content.empty()) emit_flow(section.content);
        else {
            std::vector<model::ContentRef> refs;
            refs.reserve(layouts.size());
            for (const auto& pl : layouts) refs.push_back({model::ContentType::kParagraph, pl.paragraph->paragraph_id});
            emit_flow(refs);
        }

        if (page_has_body || current.lines.empty()) {
            if (section.page_setup.vertical_alignment != model::VerticalAlignment::kTop && page_has_body && content_height < flow_height) {
                const uint32_t free = flow_height - content_height;
                const uint32_t shift = section.page_setup.vertical_alignment == model::VerticalAlignment::kCenter
                                           ? free / 2
                                           : free;
                for (auto& l : current.lines) l.y_twips += shift;
                for (auto& l : current.header_lines) l.y_twips += shift;
                for (auto& l : current.footer_lines) l.y_twips += shift;
                for (auto& t : current.tables) {
                    t.y_twips += shift;
                    for (auto& r : t.rows) {
                        r.y_twips += shift;
                        for (auto& c : r.cells) {
                            c.y_twips += shift;
                            for (auto& l : c.lines) l.y_twips += shift;
                        }
                    }
                }
            }
            out.pages.push_back(std::move(current));
        }
    }

    const PhaseContext ctx{*resolver_, *metrics_, options_, paragraph_cache, by_id, section_list};
    NoteState note_state;

    // Footnotes resolve against the final body pagination and own the visible marker labels.
    layout_footnotes(ctx, notes, out, note_state);

    // Endnotes are a terminal story paginated after the last section page.
    layout_endnotes(ctx, notes, out, note_state);

    // Page numbering and first-page-specific headers are document-global in the
    // current model; validate monotonic numbering as an internal invariant.
    for (std::size_t i = 0; i < out.pages.size(); ++i) out.pages[i].page_number = static_cast<uint32_t>(i + 1);

    // Place floating objects using the first positioned line of the anchor paragraph.
    place_floating_objects(objects, out);

    return out;
}

DocumentLayoutResult LayoutPaginator::layout(const model::Sections& sections,
                                          const model::DocumentContent& content,
                                          const model::Tables& tables,
                                          ParagraphLayoutCache* paragraph_cache,
                                          const model::DocumentObjects* objects) const {
    static const model::FootnotesEndnotes empty_notes{};
    return layout(sections, content, tables, empty_notes, paragraph_cache, objects);
}

DocumentLayoutResult LayoutPaginator::layout(const model::Sections& sections,
                                          const model::DocumentContent& content,
                                          ParagraphLayoutCache* paragraph_cache,
                                          const model::DocumentObjects* objects) const {
    static const model::Tables empty_tables{};
    return layout(sections, content, empty_tables, model::FootnotesEndnotes{}, paragraph_cache, objects);
}

} // namespace idoc::layout
