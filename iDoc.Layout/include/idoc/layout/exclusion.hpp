// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
// Track 2 — floating-object exclusion geometry.
// Framework-independent: computes where text may flow given placed floats.

#include "idoc/layout/line_breaker.hpp"
#include "idoc/model/objects.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace idoc::layout {

// Axis-aligned exclusion in page/content coordinates (twips).
struct ExclusionRect {
    int32_t x = 0;
    int32_t y = 0;
    int32_t width = 0;
    int32_t height = 0;
    model::WrapMode wrap = model::WrapMode::kSquare;
    std::string object_id;

    int32_t right() const { return x + width; }
    int32_t bottom() const { return y + height; }
    bool empty() const { return width <= 0 || height <= 0; }
};

// Horizontal span where text may be placed within a content band.
struct AvailableSpan {
    int32_t x0 = 0;
    int32_t x1 = 0;
    int32_t width() const { return x1 > x0 ? x1 - x0 : 0; }
};

// True when this wrap mode carves space out of the text flow.
inline bool wrap_excludes_text(model::WrapMode w) {
    using model::WrapMode;
    return w == WrapMode::kSquare || w == WrapMode::kTight || w == WrapMode::kThrough ||
           w == WrapMode::kTopBottom;
}

// True when text may still appear to the left/right of the object (same band).
inline bool wrap_allows_side_text(model::WrapMode w) {
    using model::WrapMode;
    return w == WrapMode::kSquare || w == WrapMode::kTight || w == WrapMode::kThrough;
}

// Build page-space exclusion rects from document objects once their anchors
// have been resolved to (page, x, y). Behind/InFront/Inline produce no exclusion.
std::vector<ExclusionRect> exclusions_from_objects(
    const model::DocumentObjects& objects,
    // For each object_id: page-relative top-left of the object in twips.
    const std::vector<ExclusionRect>& placed /* already in page coords; wrap copied */);

// Compute available horizontal spans inside [content_left, content_right]
// for the vertical band [band_y, band_y + band_height).
// - TopBottom floats that intersect the band consume the full content width.
// - Square/Tight/Through subtract their horizontal intervals.
// - BehindText / InFrontOfText / Inline are ignored.
std::vector<AvailableSpan> available_spans_for_band(
    int32_t content_left,
    int32_t content_right,
    int32_t band_y,
    int32_t band_height,
    const std::vector<ExclusionRect>& exclusions);

// Convenience: widest single span (common for simple Square wrap on one side).
// Returns 0 if the band is fully blocked (e.g. TopBottom).
int32_t max_available_width_for_band(
    int32_t content_left,
    int32_t content_right,
    int32_t band_y,
    int32_t band_height,
    const std::vector<ExclusionRect>& exclusions);

// Place a float relative to an anchor point (paragraph/line origin) using the
// object's position offsets. Does not yet resolve page/margin/column anchors
// beyond applying the raw x/y offsets — full anchor resolution is sub-gate 2.3.
ExclusionRect place_object_at_anchor(const model::DocumentObject& obj,
                                     int32_t anchor_x_twips,
                                     int32_t anchor_y_twips);

// Build a LineWidthFn that applies exclusion geometry in content-column
// coordinates (x=0..content_width, y measured from the paragraph's first line).
inline LineWidthFn make_exclusion_width_fn(int32_t content_width,
                                          std::vector<ExclusionRect> exclusions) {
    return [content_width, exclusions = std::move(exclusions)](
               bool /*first*/, uint32_t y_offset, uint32_t estimated_height) -> uint32_t {
        if (content_width <= 0) return 0;
        const int32_t band_h = estimated_height > 0 ? static_cast<int32_t>(estimated_height) : 240;
        const int32_t w = max_available_width_for_band(
            0, content_width, static_cast<int32_t>(y_offset), band_h, exclusions);
        return w > 0 ? static_cast<uint32_t>(w) : 0;
    };
}

// Build a LineOffsetFn that returns the left-edge x0 of the widest available span for a band,
// shifting lines clear of floats placed on the left side of the column.
inline LineOffsetFn make_exclusion_offset_fn(int32_t content_width,
                                             std::vector<ExclusionRect> exclusions) {
    return [content_width, exclusions = std::move(exclusions)](
               bool /*first*/, uint32_t y_offset, uint32_t estimated_height) -> int32_t {
        if (content_width <= 0) return 0;
        const int32_t band_h = estimated_height > 0 ? static_cast<int32_t>(estimated_height) : 240;
        const auto spans = available_spans_for_band(
            0, content_width, static_cast<int32_t>(y_offset), band_h, exclusions);
        int32_t best_w = -1, best_x0 = 0;
        for (const auto& s : spans) {
            if (s.width() > best_w) { best_w = s.width(); best_x0 = s.x0; }
        }
        return best_x0;
    };
}

} // namespace idoc::layout
