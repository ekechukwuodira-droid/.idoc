// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/typography/text_services.hpp"

#include <algorithm>

namespace idoc::typography {

TextMetricsProvider::TextMetricsProvider(const layout::TextMetrics& metrics) noexcept
    : metrics_(&metrics) {
    capabilities_.grapheme_segmentation = true;
    capabilities_.line_breaking = true;
    capabilities_.hyphenation = true;
    capabilities_.script_detection = true;

    if (const auto* word = dynamic_cast<const layout::WordTextMetrics*>(&metrics)) {
        capabilities_.real_font_metrics = word->has_real_typography_backend();
        capabilities_.glyph_shaping = capabilities_.real_font_metrics;
        capabilities_.font_fallback = capabilities_.real_font_metrics;
        capabilities_.kerning = capabilities_.real_font_metrics;
        capabilities_.ligatures = capabilities_.real_font_metrics;
        // Bidi ordering remains a Unicode/layout responsibility; the provider
        // accepts bidi level and preserves it in glyph runs.
        capabilities_.bidi = true;
    } else {
        capabilities_.bidi = true;
    }
}

const TextServiceCapabilities& TextMetricsProvider::capabilities() const noexcept {
    return capabilities_;
}

layout::GlyphShapedRun TextMetricsProvider::shape(const std::string& display_utf8,
                                                  const std::string& source_utf8,
                                                  const model::FontRef& font,
                                                  const layout::TextStyle& style,
                                                  const std::string& locale,
                                                  uint8_t bidi_level) const {
    return metrics_->shape_glyph_run(display_utf8, source_utf8, font, style, locale, bidi_level);
}

layout::FontVerticalMetrics TextMetricsProvider::metrics(const model::FontRef& font,
                                                         float size_pt, bool bold,
                                                         bool italic) const {
    return metrics_->font_vertical_metrics(font, size_pt, bold, italic);
}

bool TextServices::validate_cluster_map(const layout::GlyphShapedRun& shaped,
                                        std::string* diagnostic) {
    if (!shaped.validate(diagnostic)) return false;
    for (const auto& run : shaped.runs) {
        if (run.cluster_map.empty()) continue;
        if (run.cluster_map.back() != run.glyphs.size()) {
            if (diagnostic) *diagnostic = "cluster map sentinel does not equal glyph count";
            return false;
        }
        if (!std::is_sorted(run.cluster_map.begin(), run.cluster_map.end())) {
            if (diagnostic) *diagnostic = "cluster map is not monotonic";
            return false;
        }
    }
    return true;
}

} // namespace idoc::typography
