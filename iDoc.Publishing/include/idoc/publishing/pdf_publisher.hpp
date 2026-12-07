// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once

#include "idoc/publishing/publishing.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace idoc::publishing {

struct PdfPreflightIssue {
    enum class Severity : uint8_t { kInfo, kWarning, kError };
    Severity severity = Severity::kInfo;
    std::string code;
    std::string message;
    uint32_t page = 0;
};

struct PdfPublishOptions {
    PdfOptions writer{};
    bool fail_on_warnings = false;
    bool require_positive_page_bounds = true;
    bool require_finite_text_metrics = true;
    std::string subject;
    std::string keywords;
    std::string creator = "iPageMaker";
};

struct PdfPublishReport {
    bool ok = false;
    uint32_t pages = 0;
    uint64_t text_commands = 0;
    uint64_t image_commands = 0;
    uint64_t link_commands = 0;
    uint64_t bytes = 0;
    std::vector<PdfPreflightIssue> issues;
};

class PdfPublisher final {
public:
    static bool preflight(const render::DisplayList& list,
                          const PdfPublishOptions& options,
                          PdfPublishReport* report = nullptr,
                          std::string* error = nullptr);

    static bool publish(const render::DisplayList& list,
                        const PdfPublishOptions& options,
                        std::vector<uint8_t>& out,
                        const ResourceProvider& resources = {},
                        PdfPublishReport* report = nullptr,
                        std::string* error = nullptr);
};

} // namespace idoc::publishing
