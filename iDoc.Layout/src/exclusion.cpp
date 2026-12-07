// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/layout/exclusion.hpp"
#include <algorithm>
#include <cstdint>

namespace idoc::layout {
namespace {

bool bands_overlap(int32_t y0, int32_t h0, int32_t y1, int32_t h1) {
    if (h0 <= 0 || h1 <= 0) return false;
    const int32_t a0 = y0, a1 = y0 + h0;
    const int32_t b0 = y1, b1 = y1 + h1;
    return a0 < b1 && b0 < a1;
}

// Merge overlapping/adjacent spans.
std::vector<AvailableSpan> merge_spans(std::vector<AvailableSpan> spans) {
    if (spans.empty()) return spans;
    std::sort(spans.begin(), spans.end(),
              [](const AvailableSpan& a, const AvailableSpan& b) { return a.x0 < b.x0; });
    std::vector<AvailableSpan> out;
    out.push_back(spans.front());
    for (std::size_t i = 1; i < spans.size(); ++i) {
        auto& last = out.back();
        if (spans[i].x0 <= last.x1) {
            last.x1 = std::max(last.x1, spans[i].x1);
        } else {
            out.push_back(spans[i]);
        }
    }
    return out;
}

// Subtract [cut0, cut1) from span list.
std::vector<AvailableSpan> subtract_interval(std::vector<AvailableSpan> spans,
                                             int32_t cut0, int32_t cut1) {
    if (cut1 <= cut0) return spans;
    std::vector<AvailableSpan> out;
    for (const auto& s : spans) {
        if (cut1 <= s.x0 || cut0 >= s.x1) {
            out.push_back(s);
            continue;
        }
        if (s.x0 < cut0) out.push_back({s.x0, std::min(s.x1, cut0)});
        if (s.x1 > cut1) out.push_back({std::max(s.x0, cut1), s.x1});
    }
    // Drop empty
    std::vector<AvailableSpan> cleaned;
    for (const auto& s : out)
        if (s.width() > 0) cleaned.push_back(s);
    return cleaned;
}

} // namespace

std::vector<ExclusionRect> exclusions_from_objects(
    const model::DocumentObjects& /*objects*/,
    const std::vector<ExclusionRect>& placed) {
    std::vector<ExclusionRect> out;
    out.reserve(placed.size());
    for (const auto& r : placed) {
        if (r.empty() || !wrap_excludes_text(r.wrap)) continue;
        out.push_back(r);
    }
    return out;
}

std::vector<AvailableSpan> available_spans_for_band(
    int32_t content_left,
    int32_t content_right,
    int32_t band_y,
    int32_t band_height,
    const std::vector<ExclusionRect>& exclusions) {
    if (content_right <= content_left || band_height <= 0)
        return {};

    // TopBottom that intersects the band blocks everything.
    for (const auto& e : exclusions) {
        if (e.wrap != model::WrapMode::kTopBottom || e.empty()) continue;
        if (bands_overlap(band_y, band_height, e.y, e.height))
            return {};
    }

    std::vector<AvailableSpan> spans{{content_left, content_right}};
    for (const auto& e : exclusions) {
        if (e.empty() || !wrap_allows_side_text(e.wrap)) continue;
        if (!bands_overlap(band_y, band_height, e.y, e.height)) continue;
        spans = subtract_interval(std::move(spans), e.x, e.right());
        if (spans.empty()) break;
    }
    return merge_spans(std::move(spans));
}

int32_t max_available_width_for_band(
    int32_t content_left,
    int32_t content_right,
    int32_t band_y,
    int32_t band_height,
    const std::vector<ExclusionRect>& exclusions) {
    const auto spans = available_spans_for_band(content_left, content_right, band_y, band_height, exclusions);
    int32_t best = 0;
    for (const auto& s : spans) best = std::max(best, s.width());
    return best;
}

ExclusionRect place_object_at_anchor(const model::DocumentObject& obj,
                                     int32_t anchor_x_twips,
                                     int32_t anchor_y_twips) {
    ExclusionRect r;
    r.object_id = obj.object_id;
    r.wrap = obj.wrap;
    r.width = static_cast<int32_t>(obj.size.width_twips);
    r.height = static_cast<int32_t>(obj.size.height_twips);
    r.x = anchor_x_twips + obj.position.x_twips;
    r.y = anchor_y_twips + obj.position.y_twips;
    return r;
}

} // namespace idoc::layout
