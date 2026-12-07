// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include <cstdint>
#include <vector>

namespace idoc::render {

struct CanvasPageMetrics {
    uint32_t page_number = 1;
    int32_t width_twips = 0;
    int32_t height_twips = 0;
    int32_t top_twips = 0;
};

struct CanvasViewport {
    float scroll_x = 0.0f;
    float scroll_y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    float zoom = 1.0f;
    uint32_t overscan_pages = 1;
};

struct VisiblePageRange {
    uint32_t first_page = 0;
    uint32_t last_page = 0;
    bool empty = true;
};

class PageCanvasModel final {
public:
    void set_pages(std::vector<CanvasPageMetrics> pages);
    void set_viewport(CanvasViewport viewport);
    const CanvasViewport& viewport() const noexcept { return viewport_; }
    const std::vector<CanvasPageMetrics>& pages() const noexcept { return pages_; }
    VisiblePageRange visible_pages() const noexcept;
    int32_t viewport_to_page_twips_x(uint32_t page_number, float x) const noexcept;
    int32_t viewport_to_page_twips_y(uint32_t page_number, float y) const noexcept;
    bool page_at(float viewport_x, float viewport_y, uint32_t& page_number) const noexcept;

private:
    std::vector<CanvasPageMetrics> pages_;
    CanvasViewport viewport_{};
};

} // namespace idoc::render
