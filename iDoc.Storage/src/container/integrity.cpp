// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/container/integrity.hpp"
namespace idoc {
void IntegrityReport::error(std::string code,std::string message,uint32_t block_id,uint32_t type_id){valid=false;issues.push_back({IntegritySeverity::kError,std::move(code),std::move(message),block_id,type_id});}
void IntegrityReport::warning(std::string code,std::string message,uint32_t block_id,uint32_t type_id){issues.push_back({IntegritySeverity::kWarning,std::move(code),std::move(message),block_id,type_id});}
}
