// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/layout/layout_engine.hpp"
#include <algorithm>
#include <limits>
#include <sstream>
#include <unordered_set>

namespace idoc::layout {
namespace {
constexpr uint32_t kInvalidParent = std::numeric_limits<uint32_t>::max();

std::string key_for(const LayoutFragmentId& id, FragmentRole role) {
    return std::to_string(static_cast<unsigned>(role)) + ":" +
           std::to_string(static_cast<unsigned>(id.object.kind)) + ":" +
           id.object.source_id + ":" + std::to_string(id.fragment_index);
}

bool contains(const FragmentRect& outer, const FragmentRect& inner) {
    const int64_t ox2 = static_cast<int64_t>(outer.x_twips) + outer.width_twips;
    const int64_t oy2 = static_cast<int64_t>(outer.y_twips) + outer.height_twips;
    const int64_t ix2 = static_cast<int64_t>(inner.x_twips) + inner.width_twips;
    const int64_t iy2 = static_cast<int64_t>(inner.y_twips) + inner.height_twips;
    return inner.x_twips >= outer.x_twips && inner.y_twips >= outer.y_twips && ix2 <= ox2 && iy2 <= oy2;
}

uint32_t add_node(LayoutFragmentTree& tree, PhysicalLayoutFragment node) {
    const uint32_t index = static_cast<uint32_t>(tree.nodes.size());
    const auto key = key_for(node.id, node.role);
    tree.by_key.emplace(key, index);
    tree.nodes.push_back(std::move(node));
    return index;
}

void attach(LayoutFragmentTree& tree, uint32_t parent, uint32_t child) {
    if (parent == kInvalidParent || parent >= tree.nodes.size() || child >= tree.nodes.size()) return;
    tree.nodes[child].parent = parent;
    tree.nodes[parent].children.push_back(child);
}

} // namespace

LayoutFlow FlowBuilder::build(const model::Sections& sections,
                              const model::DocumentContent& content,
                              const model::Tables& tables,
                              const model::FootnotesEndnotes& notes,
                              const model::DocumentObjects* objects) const {
    LayoutFlow flow;
    for (const auto& p : content.paragraphs) flow.blocks.push_back({p.paragraph_id, FlowKind::Paragraph});
    for (const auto& t : tables.tables) flow.tables.push_back({t.table_id, FlowKind::Table});
    for (const auto& s : sections.sections) flow.blocks.push_back({s.section_id, FlowKind::Section});
    for (const auto& n : notes.footnotes) flow.notes.push_back({n.note_id, FlowKind::Note});
    for (const auto& n : notes.endnotes) flow.notes.push_back({n.note_id, FlowKind::Note});
    if (objects) for (const auto& o : objects->objects) flow.objects.push_back({o.object_id, FlowKind::Object});
    return flow;
}

LayoutConstraints ConstraintResolver::resolve(const LayoutFlow& flow,
                                               const model::Sections& sections,
                                               std::vector<std::string>& warnings) const {
    LayoutConstraints c;
    if (flow.tables.size() > 100000) warnings.push_back("Large table graph: pagination constraints will be evaluated incrementally.");
    if (sections.sections.empty()) return c;
    for (const auto& s : sections.sections) {
        if (s.page_setup.columns.count == 0) warnings.push_back("Section '" + s.section_id + "' has zero columns; normalized to one.");
    }
    return c;
}

LayoutFragmentTree LayoutPublisher::build_fragment_tree(const DocumentLayoutResult& result) {
    LayoutFragmentTree tree;
    std::unordered_map<std::string, uint32_t> line_fragment_indices;
    std::unordered_map<std::string, uint32_t> note_fragment_indices;
    std::unordered_map<std::string, uint32_t> object_fragment_indices;
    for (const auto& page : result.pages) {
        PhysicalLayoutFragment page_node;
        page_node.id = {{"page:" + std::to_string(page.page_number), FlowKind::Document}, 0};
        page_node.role = FragmentRole::Page;
        page_node.rect = {0, 0, page.width_twips, page.height_twips};
        page_node.page = page.page_number;
        const uint32_t page_index = add_node(tree, std::move(page_node));
        tree.page_roots.push_back(page_index);

        std::vector<std::tuple<uint32_t, FragmentRect, uint32_t>> cells;
        std::vector<std::pair<uint32_t, FragmentRect>> rows;
        std::vector<std::pair<uint32_t, FragmentRect>> tables;

        for (const auto& table : page.tables) {
            PhysicalLayoutFragment n;
            n.id = table.fragment_id;
            n.role = FragmentRole::Table;
            n.rect = {static_cast<int32_t>(table.x_twips), static_cast<int32_t>(table.y_twips), table.width_twips, table.height_twips};
            n.page = page.page_number;
            n.continues_from_previous = table.continued_from_previous;
            n.continues_after = table.continues_after;
            const uint32_t ti = add_node(tree, std::move(n));
            tables.push_back({ti, tree.nodes[ti].rect});

            for (const auto& row : table.rows) {
                PhysicalLayoutFragment rn;
                rn.id = row.fragment_id;
                rn.role = FragmentRole::TableRow;
                rn.rect = {static_cast<int32_t>(table.x_twips), static_cast<int32_t>(row.y_twips), table.width_twips, row.height_twips};
                rn.page = page.page_number;
                rn.continues_from_previous = row.continuation;
                const uint32_t ri = add_node(tree, std::move(rn));
                rows.push_back({ri, tree.nodes[ri].rect});
                attach(tree, ti, ri);
                for (const auto& cell : row.cells) {
                    PhysicalLayoutFragment cn;
                    cn.id = cell.fragment_id;
                    cn.role = FragmentRole::TableCell;
                    cn.rect = {static_cast<int32_t>(cell.x_twips), static_cast<int32_t>(cell.y_twips), cell.width_twips, cell.height_twips};
                    cn.page = page.page_number;
                    const uint32_t ci = add_node(tree, std::move(cn));
                    cells.push_back({ci, tree.nodes[ci].rect, ti});
                    attach(tree, ri, ci);
                    for (std::size_t li = 0; li < cell.lines.size(); ++li) {
                        const auto& line = cell.lines[li];
                        PhysicalLayoutFragment ln;
                        ln.id = {{line.paragraph_id, FlowKind::Paragraph}, line_fragment_indices[line.paragraph_id]++};
                        ln.role = FragmentRole::ParagraphLine;
                        ln.rect = {static_cast<int32_t>(line.x_twips), static_cast<int32_t>(line.y_twips), line.line.content_width_twips, line.line.height_twips};
                        ln.page = page.page_number;
                        const uint32_t lii = add_node(tree, std::move(ln));
                        attach(tree, ci, lii);
                    }
                }
            }
        }

        auto smallest_container = [&](const FragmentRect& r, const std::vector<std::tuple<uint32_t, FragmentRect, uint32_t>>& candidates, uint32_t excluded_owner = kInvalidParent) {
            uint32_t best = page_index;
            uint64_t best_area = std::numeric_limits<uint64_t>::max();
            for (const auto& c : candidates) {
                if (std::get<2>(c) == excluded_owner) continue;
                if (!contains(std::get<1>(c), r)) continue;
                const uint64_t area = static_cast<uint64_t>(std::get<1>(c).width_twips) * std::get<1>(c).height_twips;
                if (area < best_area) { best = std::get<0>(c); best_area = area; }
            }
            return best;
        };

        // Nested table fragments are attached to the smallest containing cell.
        // Top-level tables remain children of the page. This is the physical
        // hierarchy that pagination/rendering consumers use; no child table is
        // flattened merely because its logical owner is a cell.
        for (const auto& t : tables) {
            const auto parent = smallest_container(tree.nodes[t.first].rect, cells, t.first);
            attach(tree, parent, t.first);
        }

        for (const auto& line : page.lines) {
            PhysicalLayoutFragment n;
            n.id = { {line.paragraph_id, FlowKind::Paragraph}, line_fragment_indices[line.paragraph_id]++ };
            n.role = FragmentRole::ParagraphLine;
            n.rect = {static_cast<int32_t>(line.x_twips), static_cast<int32_t>(line.y_twips), line.line.content_width_twips, line.line.height_twips};
            n.page = page.page_number;
            const uint32_t ni = add_node(tree, std::move(n));
            const auto parent = smallest_container(tree.nodes[ni].rect, cells);
            attach(tree, parent, ni);
        }
        for (const auto& note : page.note_lines) {
            PhysicalLayoutFragment n;
            n.id = {{note.note_id, FlowKind::Note}, note_fragment_indices[note.note_id]++};
            n.role = FragmentRole::NoteLine;
            n.rect = {static_cast<int32_t>(note.x_twips), static_cast<int32_t>(note.y_twips), note.width_twips, note.line.line.height_twips};
            n.page = page.page_number;
            n.continues_from_previous = note.continuation;
            const uint32_t ni = add_node(tree, std::move(n));
            attach(tree, page_index, ni);
        }
        for (const auto& object : page.objects) {
            PhysicalLayoutFragment n;
            n.id = {{object.object_id, FlowKind::Object}, object_fragment_indices[object.object_id]++};
            n.role = FragmentRole::Object;
            n.rect = {object.x_twips, object.y_twips, object.width_twips, object.height_twips};
            n.page = page.page_number;
            const uint32_t ni = add_node(tree, std::move(n));
            attach(tree, page_index, ni);
        }
    }
    return tree;
}

bool LayoutPublisher::validate_fragment_tree(const LayoutFragmentTree& tree, std::string* error) {
    std::unordered_set<std::string> ids;
    for (std::size_t i = 0; i < tree.nodes.size(); ++i) {
        const auto& n = tree.nodes[i];
        const auto key = key_for(n.id, n.role);
        if (!ids.insert(key).second) { if (error) *error = "duplicate fragment identity: " + key; return false; }
        if (n.parent != kInvalidParent && n.parent >= tree.nodes.size()) { if (error) *error = "invalid fragment parent"; return false; }
        for (const auto child : n.children) {
            if (child >= tree.nodes.size() || tree.nodes[child].parent != i) { if (error) *error = "broken fragment parent/child relation"; return false; }
        }
    }
    for (const auto root : tree.page_roots) if (root >= tree.nodes.size() || tree.nodes[root].role != FragmentRole::Page) { if (error) *error = "invalid page root"; return false; }
    return true;
}

bool LayoutPublisher::validate_pagination(const DocumentLayoutResult& result, std::string* error) {
    if (result.pages.empty()) {
        if (error) *error = "pagination produced no pages";
        return false;
    }
    std::unordered_map<std::string, uint32_t> last_table_fragment;
    std::unordered_map<std::string, uint16_t> table_depth;
    for (std::size_t pi = 0; pi < result.pages.size(); ++pi) {
        const auto& page = result.pages[pi];
        if (page.page_number != pi + 1) {
            if (error) *error = "page numbers are not contiguous";
            return false;
        }
        if (page.width_twips == 0 || page.height_twips == 0) {
            if (error) *error = "page has zero physical dimensions";
            return false;
        }
        const auto inside = [&](int64_t x, int64_t y, int64_t w, int64_t h) {
            return x >= 0 && y >= 0 && w >= 0 && h >= 0 &&
                   x + w <= static_cast<int64_t>(page.width_twips) &&
                   y + h <= static_cast<int64_t>(page.height_twips);
        };
        for (const auto& t : page.tables) {
            if (t.width_twips == 0 || t.height_twips == 0 ||
                !inside(t.x_twips, t.y_twips, t.width_twips, t.height_twips)) {
                if (error) *error = "table fragment has invalid page geometry: " + t.table_id;
                return false;
            }
            auto it = last_table_fragment.find(t.table_id);
            if (it != last_table_fragment.end() && t.fragment_index <= it->second && !t.continued_from_previous) {
                if (error) *error = "table fragment index regressed without continuation: " + t.table_id;
                return false;
            }
            last_table_fragment[t.table_id] = t.fragment_index;
            auto depth_it = table_depth.find(t.table_id);
            if (depth_it == table_depth.end()) table_depth.emplace(t.table_id, t.nesting_depth);
            else if (depth_it->second != t.nesting_depth) {
                if (error) *error = "table nesting depth changed across fragments: " + t.table_id;
                return false;
            }
            for (const auto& row : t.rows) {
                if (row.height_twips == 0 || row.y_twips < t.y_twips ||
                    static_cast<uint64_t>(row.y_twips) + row.height_twips >
                        static_cast<uint64_t>(t.y_twips) + t.height_twips) {
                    if (error) *error = "table row escapes its table fragment: " + t.table_id;
                    return false;
                }
                for (const auto& cell : row.cells) {
                    if (cell.width_twips == 0 || cell.height_twips == 0 ||
                        cell.x_twips < t.x_twips || cell.y_twips < row.y_twips ||
                        static_cast<uint64_t>(cell.x_twips) + cell.width_twips >
                            static_cast<uint64_t>(t.x_twips) + t.width_twips ||
                        static_cast<uint64_t>(cell.y_twips) + cell.height_twips >
                            static_cast<uint64_t>(row.y_twips) + row.height_twips) {
                        if (error) *error = "table cell escapes its row/table geometry: " + t.table_id;
                        return false;
                    }
                }
            }
        }
        for (const auto& line : page.lines) {
            if (line.line.height_twips == 0 || !inside(line.x_twips, line.y_twips,
                                                        line.line.content_width_twips, line.line.height_twips)) {
                if (error) *error = "body line escapes page geometry";
                return false;
            }
        }
    }
    return true;
}

void LayoutPublisher::publish(DocumentLayoutResult& result) const {
    // Publication is the immutable boundary: the fragment tree is built only
    // after pagination is complete, so renderers never reconstruct hierarchy.
    std::string pagination_error;
    if (!validate_pagination(result, &pagination_error))
        result.warnings.push_back("Pagination validation failed: " + pagination_error);
    result.fragment_tree = build_fragment_tree(result);
    std::string error;
    if (!validate_fragment_tree(result.fragment_tree, &error)) result.warnings.push_back("Fragment tree validation failed: " + error);
}

LayoutPipeline::LayoutPipeline(const resolve::StyleResolver& resolver,
                               const TextMetrics& metrics,
                               LineBreakerOptions options)
    : resolver_(&resolver), metrics_(&metrics), options_(std::move(options)) {}

DocumentLayoutResult LayoutPipeline::run(const model::Sections& sections,
                                         const model::DocumentContent& content,
                                         const model::Tables& tables,
                                         const model::FootnotesEndnotes& notes,
                                         ParagraphLayoutCache* paragraph_cache,
                                         const model::DocumentObjects* objects) const {
    FlowBuilder flow_builder;
    const auto flow = flow_builder.build(sections, content, tables, notes, objects);
    ConstraintResolver constraint_resolver;
    std::vector<std::string> preflight_warnings;
    const auto constraints = constraint_resolver.resolve(flow, sections, preflight_warnings);
    (void)constraints;
    LayoutPaginator paginator(*resolver_, *metrics_, options_);
    auto result = paginator.layout(sections, content, tables, notes, paragraph_cache, objects);
    result.warnings.insert(result.warnings.begin(), preflight_warnings.begin(), preflight_warnings.end());
    LayoutPublisher publisher;
    publisher.publish(result);
    return result;
}

} // namespace idoc::layout
