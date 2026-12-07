// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/render/page_canvas.hpp"
#include <algorithm>
#include <cmath>

namespace idoc::render {

void PageCanvasModel::set_pages(std::vector<CanvasPageMetrics> pages) {
    std::sort(pages.begin(), pages.end(), [](const auto& a, const auto& b) {
        return a.page_number < b.page_number;
    });
    pages_ = std::move(pages);
}

void PageCanvasModel::set_viewport(CanvasViewport viewport) {
    viewport.zoom = std::max(0.01f, viewport.zoom);
    viewport.scroll_x = std::max(0.0f, viewport.scroll_x);
    viewport.scroll_y = std::max(0.0f, viewport.scroll_y);
    viewport.width = std::max(0.0f, viewport.width);
    viewport.height = std::max(0.0f, viewport.height);
    viewport.overscan_pages = std::min<uint32_t>(viewport.overscan_pages, 32);
    viewport_ = viewport;
}

VisiblePageRange PageCanvasModel::visible_pages() const noexcept {
    if (pages_.empty()) return {};
    const float top = viewport_.scroll_y;
    const float bottom = top + viewport_.height;
    uint32_t first = pages_.front().page_number;
    uint32_t last = pages_.back().page_number;
    bool found = false;
    auto firstIt = std::lower_bound(pages_.begin(), pages_.end(), top,
        [&](const auto& page, float value) { return page.top_twips * viewport_.zoom + page.height_twips * viewport_.zoom < value; });
    if (firstIt != pages_.end()) {
        for (auto it = firstIt; it != pages_.end(); ++it) {
            const float y = it->top_twips * viewport_.zoom;
            if (y > bottom) break;
            const float h = it->height_twips * viewport_.zoom;
            if (y + h >= top && y <= bottom) {
                if (!found) first = it->page_number;
                last = it->page_number;
                found = true;
            }
        }
    }
    if (!found) {
        const float target = top;
        const auto it = std::lower_bound(pages_.begin(), pages_.end(), target,
            [&](const auto& page, float value) { return page.top_twips * viewport_.zoom + page.height_twips * viewport_.zoom < value; });
        const auto index = static_cast<size_t>(std::distance(pages_.begin(), it));
        const auto clamped = std::min(index, pages_.size() - 1);
        first = last = pages_[clamped].page_number;
    }
    const auto firstPageIt = std::find_if(pages_.begin(), pages_.end(), [&](const auto& p) { return p.page_number == first; });
    const auto lastPageIt = std::find_if(pages_.begin(), pages_.end(), [&](const auto& p) { return p.page_number == last; });
    const size_t firstIndex = static_cast<size_t>(std::distance(pages_.begin(), firstPageIt));
    const size_t lastIndex = static_cast<size_t>(std::distance(pages_.begin(), lastPageIt));
    const size_t overscan = viewport_.overscan_pages;
    first = pages_[firstIndex > overscan ? firstIndex - overscan : 0].page_number;
    last = pages_[std::min(pages_.size() - 1, lastIndex + overscan)].page_number;
    return {first, last, false};
}

int32_t PageCanvasModel::viewport_to_page_twips_x(uint32_t page_number, float x) const noexcept {
    const auto it = std::find_if(pages_.begin(), pages_.end(), [&](const auto& p) { return p.page_number == page_number; });
    if (it == pages_.end()) return 0;
    return static_cast<int32_t>(std::lround((x + viewport_.scroll_x) / viewport_.zoom));
}

int32_t PageCanvasModel::viewport_to_page_twips_y(uint32_t page_number, float y) const noexcept {
    const auto it = std::find_if(pages_.begin(), pages_.end(), [&](const auto& p) { return p.page_number == page_number; });
    if (it == pages_.end()) return 0;
    return static_cast<int32_t>(std::lround((y + viewport_.scroll_y - it->top_twips * viewport_.zoom) / viewport_.zoom));
}

bool PageCanvasModel::page_at(float viewport_x, float viewport_y, uint32_t& page_number) const noexcept {
    const float y = viewport_y + viewport_.scroll_y;
    const float x = viewport_x + viewport_.scroll_x;
    for (const auto& page : pages_) {
        const float top = page.top_twips * viewport_.zoom;
        const float bottom = top + page.height_twips * viewport_.zoom;
        const float right = page.width_twips * viewport_.zoom;
        if (x >= 0.0f && x <= right && y >= top && y <= bottom) {
            page_number = page.page_number;
            return true;
        }
    }
    return false;
}

} // namespace idoc::render
