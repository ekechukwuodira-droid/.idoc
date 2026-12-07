// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
// Table measurement and fragment emission for the paginator.
// Shared types live in paginator_internal.hpp.

#include "paginator_internal.hpp"

namespace idoc::layout::detail {

NestedEmitResult emit_measured_table_fragment(const MeasuredTable& mt,
                                              TableFragmentCursor& cursor,
                                              uint32_t table_x,
                                              uint32_t table_y,
                                              uint32_t max_bottom,
                                              uint32_t page_number,
                                              uint32_t column,
                                              std::vector<TableLayout>& out_tables,
                                              uint16_t nesting_depth) {
    const std::size_t row_begin = cursor.next_row;
    NestedEmitResult result;
    result.next_row = row_begin;
    if (!mt.table || row_begin >= mt.rows.size()) return result;
    if (cursor.nested.size() != mt.rows[row_begin].cells.size()) {
        cursor.nested.resize(mt.rows[row_begin].cells.size());
        for (std::size_t ci = 0; ci < mt.rows[row_begin].cells.size(); ++ci) {
            cursor.nested[ci].resize(mt.rows[row_begin].cells[ci].nested_tables.size());
        }
    }

    TableLayout fragment;
    fragment.table_id = mt.table->table_id;
    fragment.object_id = {fragment.table_id, FlowKind::Table};
    fragment.x_twips = table_x;
    fragment.y_twips = table_y;
    fragment.width_twips = mt.width;
    fragment.fragment_index = static_cast<uint32_t>(row_begin + cursor.fragment_serial++); // stable monotonic fragment identity
    fragment.nesting_depth = nesting_depth;
    fragment.fragment_id = {fragment.object_id, fragment.fragment_index};
    fragment.continued_from_previous = row_begin > 0;

    uint32_t y = table_y;
    std::size_t ri = row_begin;
    bool nested_pending = false;
    for (; ri < mt.rows.size(); ++ri) {
        const auto& row = mt.rows[ri];
        if (ri != row_begin || cursor.line_cursors.size() != row.cells.size())
            cursor.line_cursors.assign(row.cells.size(), 0);
        // If this row cannot fit and we already placed something, stop (continue later).
        if (y + row.height > max_bottom && ri > row_begin && max_bottom > table_y) {
            result.continues = true;
            break;
        }
        // If even the first row does not fit, still place it when at top of band to avoid stalls.
        if (y + row.height > max_bottom && ri == row_begin && y > table_y) {
            result.continues = true;
            break;
        }

        TableRowLayout out_row;
        out_row.row_id = row.row ? row.row->row_id : std::string{};
        out_row.object_id = {out_row.row_id, FlowKind::TableRow};
        out_row.fragment_id = {out_row.object_id, fragment.fragment_index};
        out_row.y_twips = y;
        out_row.height_twips = row.height;
        out_row.header = row.row && row.row->is_header_row;
        out_row.continuation = (ri > row_begin) && fragment.continued_from_previous;

        for (const auto& cell : row.cells) {
            TableCellLayout out_cell;
            out_cell.cell_id = cell.cell ? cell.cell->cell_id : std::string{};
            out_cell.object_id = {out_cell.cell_id, FlowKind::TableCell};
            out_cell.fragment_id = {out_cell.object_id, fragment.fragment_index};
            out_cell.x_twips = table_x + sum_widths(mt.column_widths, 0, cell.col);
            out_cell.width_twips = std::max<uint32_t>(1, sum_widths(mt.column_widths, cell.col, cell.col_span));
            out_cell.y_twips = y;
            out_cell.height_twips = row.height;
            if (cell.cell) {
                out_cell.vertical_align = cell.cell->vertical_align;
                out_cell.shading = cell.cell->shading_color;
                out_cell.borders = cell.cell->borders;
            }
            const std::size_t cell_index = static_cast<std::size_t>(&cell - row.cells.data());
            uint32_t ly = y;
            if (cell.cell) {
                ly += cell.cell->margin_top_twips;
                if (mt.table) ly += mt.table->props.cell_margin_top_twips;
            }
            const std::size_t line_cursor = cell_index < cursor.line_cursors.size()
                ? cursor.line_cursors[cell_index] : 0;
            for (std::size_t li = line_cursor; li < cell.lines.size(); ++li) {
                auto lb = cell.lines[li];
                const uint32_t pad_left = cell.cell ? cell.cell->margin_left_twips + (mt.table ? mt.table->props.cell_margin_left_twips : 0) : 0;
                const uint32_t pad_right = cell.cell ? cell.cell->margin_right_twips + (mt.table ? mt.table->props.cell_margin_right_twips : 0) : 0;
                lb.available_width_twips = out_cell.width_twips > pad_left + pad_right ? out_cell.width_twips - pad_left - pad_right : 1;
                PositionedLine pl;
                pl.paragraph_id = lb.paragraph_id;
                pl.object_id = {pl.paragraph_id, FlowKind::Paragraph};
                pl.fragment_id = {pl.object_id, 0};
                pl.page = page_number;
                pl.column = column;
                pl.x_twips = out_cell.x_twips + pad_left;
                pl.y_twips = ly;
                pl.line = std::move(lb);
                ly += pl.line.height_twips;
                out_cell.lines.push_back(std::move(pl));
            }
            if (cell_index < cursor.line_cursors.size()) cursor.line_cursors[cell_index] = cell.lines.size();
            // Deeper nesting: carry a child cursor tree instead of restarting
            // every nested table at row zero.
            if (cell_index >= cursor.nested.size()) cursor.nested.resize(cell_index + 1);
            auto& child_cursors = cursor.nested[cell_index];
            if (child_cursors.size() != cell.nested_tables.size())
                child_cursors.resize(cell.nested_tables.size());
            for (std::size_t ni = 0; ni < cell.nested_tables.size(); ++ni) {
                const auto& nested = cell.nested_tables[ni];
                if (!nested) continue;
                auto deeper = emit_measured_table_fragment(
                    *nested, child_cursors[ni], out_cell.x_twips, ly, max_bottom,
                    page_number, column, out_tables, static_cast<uint16_t>(nesting_depth + 1));
                ly += std::max<uint32_t>(1, deeper.height_used);
                nested_pending = nested_pending || deeper.continues;
            }
            out_row.cells.push_back(std::move(out_cell));
        }
        fragment.rows.push_back(std::move(out_row));
        y += row.height;
        result.next_row = ri + 1;
    }

    fragment.height_twips = y > table_y ? y - table_y : 0;
    fragment.continues_after = result.next_row < mt.rows.size();

    // A table can finish its own rows while one of its nested descendants is
    // still paginating. Propagate that pending state to the parent cursor;
    // otherwise a grandchild can be silently truncated after the first page.
    result.continues = fragment.continues_after || nested_pending;
    if (nested_pending && !fragment.continues_after) result.next_row = row_begin;
    if (result.continues) {
        fragment.continues_after = true;
        fragment.continuation = std::make_shared<LayoutContinuation>();
        fragment.continuation->kind = FlowKind::Table;
        fragment.continuation->object = fragment.object_id;
        fragment.continuation->fragment_index = fragment.fragment_index;
        fragment.continuation->next_index = static_cast<uint32_t>(result.next_row);
    }
    result.height_used = fragment.height_twips;
    cursor.next_row = result.next_row;
    if (!fragment.rows.empty()) out_tables.push_back(std::move(fragment));
    return result;
}

MeasuredTable measure_table(const model::Table& table,
                            const model::DocumentContent& content,
                            const model::Tables& all_tables,
                            const resolve::StyleResolver& resolver,
                            const LineBreaker& breaker,
                            uint32_t available_width,
                            std::vector<std::string>& warnings,
                            int nested_depth) {
    constexpr int kMaxNestedTableDepth = 8;
    if (nested_depth > kMaxNestedTableDepth) {
        warnings.push_back("Nested table depth limit exceeded at '" + table.table_id + "'");
        MeasuredTable empty;
        empty.table = &table;
        empty.width = std::max<uint32_t>(1, available_width);
        return empty;
    }

    MeasuredTable out;
    out.table = &table;
    out.width = table.props.preferred_width_twips
        ? std::min(table.props.preferred_width_twips, available_width)
        : available_width;
    out.width = std::max<uint32_t>(1, out.width);

    std::size_t column_count = table.columns.size();
    for (const auto& row : table.rows) {
        std::size_t required = 0;
        for (const auto& cell : row.cells) required += static_cast<std::size_t>(std::max(1, cell.col_span));
        column_count = std::max(column_count, required);
    }
    column_count = std::max<std::size_t>(1, column_count);

    // Resolve cell placements against a real occupancy grid. This makes both
    // column and row spans first-class layout geometry instead of a paint-time
    // approximation.
    std::vector<std::vector<bool>> occupied(table.rows.size(), std::vector<bool>(column_count, false));
    std::vector<std::tuple<std::size_t,std::size_t,std::size_t,std::size_t,const model::Cell*>> placements;
    for (std::size_t ri = 0; ri < table.rows.size(); ++ri) {
        for (const auto& cell : table.rows[ri].cells) {
            const std::size_t cs = static_cast<std::size_t>(std::max(1, cell.col_span));
            const std::size_t rs = static_cast<std::size_t>(std::max(1, cell.row_span));
            std::size_t start = 0;
            for (;;) {
                if (start + cs > column_count) {
                    const std::size_t old = column_count;
                    column_count = start + cs;
                    for (auto& r : occupied) r.resize(column_count, false);
                    (void)old;
                }
                bool free = true;
                const std::size_t end_row = std::min(table.rows.size(), ri + rs);
                for (std::size_t r = ri; r < end_row && free; ++r)
                    for (std::size_t c = start; c < start + cs; ++c)
                        if (occupied[r][c]) { free = false; break; }
                if (free) break;
                ++start;
            }
            const std::size_t end_row = std::min(table.rows.size(), ri + rs);
            for (std::size_t r = ri; r < end_row; ++r)
                for (std::size_t c = start; c < start + cs; ++c) occupied[r][c] = true;
            placements.emplace_back(ri, start, cs, rs, &cell);
        }
    }

    out.column_widths.assign(column_count, 0);
    uint64_t assigned = 0;
    for (std::size_t c = 0; c < column_count; ++c) {
        if (c >= table.columns.size()) continue;
        const auto& col = table.columns[c];
        if (col.width_type == model::Column::WidthType::kPercent && col.width_percent > 0.0f) {
            out.column_widths[c] = static_cast<uint32_t>(std::max(0.0f, out.width * col.width_percent / 100.0f));
        } else {
            out.column_widths[c] = col.width_twips;
        }
        assigned += out.column_widths[c];
    }

    // Auto-fit uses measured unwrapped line widths as minimums, then expands
    // columns to the table width. Fixed tables preserve explicit widths and
    // distribute unspecified columns into the remaining width.
    std::vector<uint32_t> minimums(column_count, 240);
    for (const auto& pl : placements) {
        const auto* cell = std::get<4>(pl);
        const std::size_t col = std::get<1>(pl);
        const std::size_t span = std::get<2>(pl);
        if (span != 1) continue;
        uint32_t longest = 0;
        for (const auto& ref : cell->content) {
            if (ref.type != model::ContentType::kParagraph) continue;
            auto it = std::find_if(content.paragraphs.begin(), content.paragraphs.end(),
                                   [&](const auto& p) { return p.paragraph_id == ref.content_id; });
            if (it == content.paragraphs.end()) continue;
            const auto pf = resolver.resolve_paragraph(*it);
            auto lines = breaker.break_paragraph(*it, pf, resolver, std::numeric_limits<uint32_t>::max() / 4);
            for (const auto& line : lines) longest = std::max(longest, line.content_width_twips);
        }
        const uint32_t margins = cell->margin_left_twips + cell->margin_right_twips +
                                 table.props.cell_margin_left_twips + table.props.cell_margin_right_twips;
        minimums[col] = std::max(minimums[col], longest + margins + 120);
    }

    if (table.props.layout == model::LayoutAlgorithm::kAutoFit) {
        out.column_widths = minimums;
        uint64_t min_total = 0;
        for (auto w : out.column_widths) min_total += w;
        if (min_total > out.width) {
            for (auto& w : out.column_widths)
                w = static_cast<uint32_t>(std::max<uint64_t>(1, static_cast<uint64_t>(w) * out.width / min_total));
        } else if (min_total < out.width) {
            const uint32_t extra = static_cast<uint32_t>((out.width - min_total) / column_count);
            const uint32_t remainder = static_cast<uint32_t>((out.width - min_total) % column_count);
            for (std::size_t c = 0; c < column_count; ++c) out.column_widths[c] += extra + (c < remainder ? 1u : 0u);
        }
    } else {
        std::size_t unspecified = 0;
        for (auto w : out.column_widths) if (w == 0) ++unspecified;
        const uint32_t remaining = assigned < out.width ? static_cast<uint32_t>(out.width - assigned) : 0;
        const uint32_t share = unspecified ? remaining / static_cast<uint32_t>(unspecified) : 0;
        const uint32_t rem = unspecified ? remaining % static_cast<uint32_t>(unspecified) : 0;
        std::size_t n = 0;
        for (auto& w : out.column_widths) if (w == 0) w = std::max<uint32_t>(1, share + (n++ < rem ? 1u : 0u));
        uint64_t total = 0; for (auto w : out.column_widths) total += w;
        if (total < out.width && !out.column_widths.empty()) out.column_widths.back() += static_cast<uint32_t>(out.width - total);
        if (total > out.width && !out.column_widths.empty()) {
            uint64_t over = total - out.width;
            for (auto it = out.column_widths.rbegin(); it != out.column_widths.rend() && over; ++it) {
                const uint32_t reducible = *it > 1 ? *it - 1 : 0;
                const uint32_t d = static_cast<uint32_t>(std::min<uint64_t>(over, reducible));
                *it -= d; over -= d;
            }
        }
    }

    out.rows.resize(table.rows.size());
    for (std::size_t ri = 0; ri < table.rows.size(); ++ri) out.rows[ri].row = &table.rows[ri];
    for (const auto& pl : placements) {
        const std::size_t ri = std::get<0>(pl);
        const std::size_t col = std::get<1>(pl);
        const std::size_t cs = std::get<2>(pl);
        const std::size_t rs = std::get<3>(pl);
        const auto* cell = std::get<4>(pl);
        TableCellMeasure cm;
        cm.cell = cell; cm.row = ri; cm.col = col; cm.col_span = cs; cm.row_span = rs;
        const uint32_t cell_width = std::max<uint32_t>(1, sum_widths(out.column_widths, col, cs));
        const uint32_t left = cell->margin_left_twips + table.props.cell_margin_left_twips;
        const uint32_t right = cell->margin_right_twips + table.props.cell_margin_right_twips;
        const uint32_t inner_width = cell_width > left + right ? cell_width - left - right : 1;
        for (const auto& ref : cell->content) {
            if (ref.type == model::ContentType::kTable) {
                auto nit = std::find_if(all_tables.tables.begin(), all_tables.tables.end(),
                    [&](const auto& nt) { return nt.table_id == ref.content_id; });
                if (nit == all_tables.tables.end()) {
                    warnings.push_back("Nested table reference missing table: " + ref.content_id);
                    continue;
                }
                auto nested = measure_table(*nit, content, all_tables, resolver, breaker,
                                            inner_width, warnings, nested_depth + 1);
                uint32_t nested_h = 0;
                for (const auto& nrow : nested.rows) nested_h += nrow.height;
                if (nested_h == 0) nested_h = 1;
                cm.content_height += nested_h;
                cm.nested_tables.push_back(std::make_unique<MeasuredTable>(std::move(nested)));
                continue;
            }
            auto it = std::find_if(content.paragraphs.begin(), content.paragraphs.end(),
                                   [&](const auto& p) { return p.paragraph_id == ref.content_id; });
            if (it == content.paragraphs.end()) {
                warnings.push_back("Table cell references missing paragraph: " + ref.content_id);
                continue;
            }
            const auto pf = resolver.resolve_paragraph(*it);
            auto lines = breaker.break_paragraph(*it, pf, resolver, inner_width);
            cm.lines.insert(cm.lines.end(), lines.begin(), lines.end());
            cm.content_height += pf.spacing.before + pf.spacing.after;
        }
        for (const auto& line : cm.lines) cm.content_height += line.height_twips;
        cm.content_height += cell->margin_top_twips + cell->margin_bottom_twips +
                             table.props.cell_margin_top_twips + table.props.cell_margin_bottom_twips;
        out.rows[ri].cells.push_back(std::move(cm));
        out.rows[ri].has_row_span = out.rows[ri].has_row_span || rs > 1;
    }

    // Base row heights. Row-span cells are distributed over the rows they
    // cover; ordinary cells establish the minimum for their own row.
    for (auto& row : out.rows) {
        uint32_t h = 1;
        for (const auto& cell : row.cells) if (cell.row_span == 1) h = std::max(h, cell.content_height);
        if (row.row && row.row->height_twips) {
            h = row.row->exact_height ? *row.row->height_twips : std::max(h, *row.row->height_twips);
        }
        row.height = h;
    }
    for (std::size_t ri = 0; ri < out.rows.size(); ++ri) {
        for (const auto& cell : out.rows[ri].cells) if (cell.row_span > 1) {
            const uint32_t have = [&]() { uint32_t x=0; for (std::size_t r=ri; r<std::min(out.rows.size(),ri+cell.row_span); ++r) x += out.rows[r].height; return x; }();
            if (cell.content_height > have && ri < out.rows.size()) out.rows[std::min(out.rows.size()-1, ri+cell.row_span-1)].height += cell.content_height - have;
        }
    }
    return out;
}

} // namespace idoc::layout::detail
