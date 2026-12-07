// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
// Floating object placement for the paginator.
// Shared types live in paginator_internal.hpp.

#include "paginator_internal.hpp"

namespace idoc::layout::detail {

void place_floating_objects(const model::DocumentObjects* objects, DocumentLayoutResult& out) {
    // Track 2.3 — place floating objects using the first positioned line of the
    // anchor paragraph as the origin (page coordinates).
    if (objects) {
        for (const auto& obj : objects->objects) {
            if (obj.hidden) continue;
            uint32_t page = 1;
            int32_t ax = 0, ay = 0;
            bool found = false;
            for (const auto& pg : out.pages) {
                for (const auto& line : pg.lines) {
                    if (line.paragraph_id != obj.anchor_paragraph_id) continue;
                    page = pg.page_number;
                    ax = static_cast<int32_t>(line.x_twips);
                    ay = static_cast<int32_t>(line.y_twips);
                    found = true;
                    break;
                }
                if (found) break;
            }
            if (!found && !out.pages.empty()) {
                page = out.pages.front().page_number;
                ax = static_cast<int32_t>(out.pages.front().margins.left);
                ay = static_cast<int32_t>(out.pages.front().margins.top);
            }
            PlacedObjectLayout placed;
            placed.object_id = obj.object_id;
            placed.page = page;
            placed.x_twips = ax + obj.position.x_twips;
            placed.y_twips = ay + obj.position.y_twips;
            placed.width_twips = obj.size.width_twips;
            placed.height_twips = obj.size.height_twips;
            placed.wrap = obj.wrap;
            if (obj.resource_id) placed.resource_id = *obj.resource_id;
            placed.shape_type = obj.shape_type;
            // Attach to the target page (1-based page number).
            for (auto& pg : out.pages) {
                if (pg.page_number == page) {
                    pg.objects.push_back(std::move(placed));
                    break;
                }
            }
        }
    }
}

} // namespace idoc::layout::detail
