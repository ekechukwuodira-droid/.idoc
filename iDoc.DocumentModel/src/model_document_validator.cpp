// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/model/document_validator.hpp"
#include "idoc/model/document_index.hpp"
#include <set>
#include <algorithm>

namespace idoc::model {

std::vector<ValidationIssue> validate_index(const DocumentIndex& ix) {
    std::vector<ValidationIssue> out;
    ix.ensure_fresh();

    if (ix.styles) {
        for (const auto& style : ix.styles->definitions) {
            if (!style.based_on) continue;
            const auto parent_it = std::find_if(ix.styles->definitions.begin(), ix.styles->definitions.end(),
                [&](const auto& candidate) { return candidate.style_id == *style.based_on; });
            if (parent_it != ix.styles->definitions.end()) {
                const bool compatible = style.type == parent_it->type ||
                    style.type == StyleType::kLinked || parent_it->type == StyleType::kLinked;
                if (!compatible)
                    out.push_back({Severity::kError, "style.incompatible_base", style.style_id,
                                   "Style is based on a style of an incompatible type."});
            }
        }
    }

    if (ix.document_content) {
        for (const auto& p : ix.document_content->paragraphs) {
            if (p.paragraph_id.empty())
                out.push_back({Severity::kError, "paragraph-id", {}, "Paragraph has empty identity."});
            for (const auto& r : p.runs)
                if (r.run_id.empty())
                    out.push_back({Severity::kError, "run-id", p.paragraph_id, "Run has empty identity."});
        }
    }

    // Validate the physical table grid, including row/column spans. A cell is
    // placed at the first free column on its row; its span then reserves the
    // complete rectangle. Any pre-existing reservation is a genuine merge
    // overlap and must be rejected before layout.
    if (ix.tables) {
        for (const auto& table : ix.tables->tables) {
            std::set<std::pair<std::size_t, std::size_t>> occupied;
            for (std::size_t row = 0; row < table.rows.size(); ++row) {
                std::size_t cursor = 0;
                for (const auto& cell : table.rows[row].cells) {
                    const std::size_t col_span = static_cast<std::size_t>(std::max<int32_t>(1, cell.col_span));
                    const std::size_t row_span = static_cast<std::size_t>(std::max<int32_t>(1, cell.row_span));
                    while (occupied.count({row, cursor}) != 0) ++cursor;

                    bool overlap = !table.columns.empty() && cursor + col_span > table.columns.size();
                    for (std::size_t rr = row; rr < row + row_span && !overlap; ++rr)
                        for (std::size_t cc = cursor; cc < cursor + col_span; ++cc)
                            if (occupied.count({rr, cc}) != 0) { overlap = true; break; }

                    if (overlap) {
                        out.push_back({Severity::kError, "table.merge_overlap", cell.cell_id,
                                       "Table cell span overlaps an existing merged-cell region."});
                    }

                    for (std::size_t rr = row; rr < row + row_span; ++rr)
                        for (std::size_t cc = cursor; cc < cursor + col_span; ++cc)
                            occupied.insert({rr, cc});
                    cursor += col_span;
                }
            }
        }
    }

    if (ix.objects) {
        for (const auto& object : ix.objects->objects) {
            if (object.anchor_paragraph_id.empty() || !ix.find_paragraph(object.anchor_paragraph_id))
                out.push_back({Severity::kError, "object.missing_anchor", object.object_id,
                               "Object anchor paragraph does not resolve."});
            if (object.resource_id && (!ix.resources || !ix.find_resource(*object.resource_id)))
                out.push_back({Severity::kError, "object.missing_resource", object.object_id,
                               "Object resource does not resolve: " + *object.resource_id});
        }
    }

    return out;
}

} // namespace idoc::model
