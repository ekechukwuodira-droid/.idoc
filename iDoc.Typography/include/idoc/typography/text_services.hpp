// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once

#include "idoc/layout/text_metrics.hpp"
#include "idoc/layout/unicode_text.hpp"

#include <cstdint>
#include <memory>
#include <string>

namespace idoc::typography {

// Wave 28: explicit provider contract. Layout depends on these capabilities,
// not on DirectWrite or any other platform API.
struct TextServiceCapabilities {
    bool real_font_metrics = false;
    bool glyph_shaping = false;
    bool font_fallback = false;
    bool kerning = false;
    bool ligatures = false;
    bool bidi = false;
    bool script_detection = false;
    bool grapheme_segmentation = false;
    bool line_breaking = false;
    bool hyphenation = false;
};

class ITextProvider {
public:
    virtual ~ITextProvider() = default;
    virtual const TextServiceCapabilities& capabilities() const noexcept = 0;
    virtual layout::GlyphShapedRun shape(const std::string& display_utf8,
                                         const std::string& source_utf8,
                                         const model::FontRef& font,
                                         const layout::TextStyle& style,
                                         const std::string& locale,
                                         uint8_t bidi_level) const = 0;
    virtual layout::FontVerticalMetrics metrics(const model::FontRef& font,
                                                float size_pt, bool bold,
                                                bool italic) const = 0;
};

// Adapter over the existing production TextMetrics implementation. Keeping
// this adapter small makes the provider boundary stable while preserving the
// mature DirectWrite and deterministic fallback code already in Wave 20.
class TextMetricsProvider final : public ITextProvider {
public:
    explicit TextMetricsProvider(const layout::TextMetrics& metrics) noexcept;
    const TextServiceCapabilities& capabilities() const noexcept override;
    layout::GlyphShapedRun shape(const std::string& display_utf8,
                                 const std::string& source_utf8,
                                 const model::FontRef& font,
                                 const layout::TextStyle& style,
                                 const std::string& locale,
                                 uint8_t bidi_level) const override;
    layout::FontVerticalMetrics metrics(const model::FontRef& font,
                                        float size_pt, bool bold,
                                        bool italic) const override;

private:
    const layout::TextMetrics* metrics_;
    TextServiceCapabilities capabilities_;
};

// Single entry point used by higher layers that need Unicode + text provider
// services. The object is intentionally stateless and safe to share.
class TextServices final {
public:
    explicit TextServices(const ITextProvider& provider) noexcept : provider_(&provider) {}
    explicit TextServices(ITextProvider&&) = delete; // borrowed; no temporaries

    const ITextProvider& provider() const noexcept { return *provider_; }
    const TextServiceCapabilities& capabilities() const noexcept { return provider_->capabilities(); }

    static bool validate_cluster_map(const layout::GlyphShapedRun& shaped,
                                     std::string* diagnostic = nullptr);

private:
    const ITextProvider* provider_;
};

} // namespace idoc::typography
