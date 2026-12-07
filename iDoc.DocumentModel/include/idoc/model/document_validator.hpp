// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include <string>
#include <vector>
#include <cstdint>
namespace idoc::model { enum class Severity:uint8_t{kWarning=0,kError=1}; struct ValidationIssue { Severity severity=Severity::kError; std::string code,subject_id,message; }; class DocumentIndex; std::vector<ValidationIssue> validate_index(const DocumentIndex&); }
