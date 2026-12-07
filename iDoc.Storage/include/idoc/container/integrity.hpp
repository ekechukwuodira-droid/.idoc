// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
namespace idoc {
enum class IntegritySeverity : uint8_t { kInfo=0, kWarning=1, kError=2 };
struct IntegrityIssue { IntegritySeverity severity=IntegritySeverity::kError; std::string code; std::string message; uint32_t block_id=0; uint32_t type_id=0; };
struct IntegrityReport {
    bool valid=true, checksum_valid=false, header_valid=false, manifest_valid=false, directory_valid=false, blocks_valid=false, resources_valid=false;
    std::vector<IntegrityIssue> issues;
    void error(std::string code,std::string message,uint32_t block_id=0,uint32_t type_id=0);
    void warning(std::string code,std::string message,uint32_t block_id=0,uint32_t type_id=0);
};
}
