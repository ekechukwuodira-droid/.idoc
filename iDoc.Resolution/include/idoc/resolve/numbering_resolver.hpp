// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include "idoc/model/numbering.hpp"
#include "idoc/model/paragraph.hpp"
#include "idoc/model/document_index.hpp"
#include <cstdint>
#include <string>
#include <unordered_map>
namespace idoc::resolve {
struct ResolvedNumbering { std::string display_text; model::RunProperties number_run_props; uint32_t level=0; };
class NumberingResolver {
public:
 explicit NumberingResolver(const model::NumberingDefinitions& d):definitions_(&d){}
 explicit NumberingResolver(model::NumberingDefinitions&&) = delete; // borrowed; no temporaries
 std::unordered_map<std::string,ResolvedNumbering> resolve_all(const std::vector<model::Paragraph>& paragraphs) const;
 std::unordered_map<std::string,ResolvedNumbering> resolve_all(const std::vector<model::Paragraph>& paragraphs, const model::DocumentIndex& index) const;
private: const model::NumberingDefinitions* definitions_;
};
}
