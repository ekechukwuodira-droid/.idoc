// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include "idoc/render/display_list.hpp"
#include "idoc/publishing/prepress.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace idoc::publishing {

enum class PreflightSeverity : uint8_t { kInfo=0, kWarning=1, kError=2 };
enum class PreflightCode : uint16_t {
    kNoPages=1, kInvalidPageBounds, kEmptyPage, kMissingResource, kLowResolutionImage,
    kOversetText, kMissingFont, kInvalidTextGeometry, kObjectOutsidePage, kUnsafeCropArea,
    kInvalidPrepress, kUnresolvedHyperlink, kDuplicatePageNumber, kBlankPage, kUnsupportedFeature
};
struct PreflightIssue {
    PreflightSeverity severity=PreflightSeverity::kInfo;
    PreflightCode code=PreflightCode::kUnsupportedFeature;
    uint32_t page=0;
    std::string object_id;
    std::string message;
};
struct PreflightOptions {
    int32_t minimum_image_dpi=300;
    int32_t warning_image_dpi=150;
    int32_t safety_margin_twips=360;
    bool check_blank_pages=true;
    bool check_missing_fonts=true;
    bool check_links=true;
    bool check_image_resolution=true;
    bool check_geometry=true;
    bool treat_warnings_as_errors=false;
};
struct PreflightReport {
    bool passed=false;
    uint32_t info_count=0, warning_count=0, error_count=0;
    std::vector<PreflightIssue> issues;
    bool has_errors() const noexcept { return error_count!=0; }
};
class ProductionPreflight final {
public:
    static PreflightReport run(const render::DisplayList& list,
                               const PreflightOptions& options={},
                               const PrepressPlan* plan=nullptr);
    static const char* code_name(PreflightCode code) noexcept;
    static const char* severity_name(PreflightSeverity severity) noexcept;
};
} // namespace idoc::publishing
