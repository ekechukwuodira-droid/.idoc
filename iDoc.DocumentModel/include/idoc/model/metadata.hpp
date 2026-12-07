// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <optional>
namespace idoc::model { struct CustomProperty { std::string key,value; bool operator==(const CustomProperty&o)const{return key==o.key&&value==o.value;} }; struct Metadata { std::string document_id; std::optional<std::string> title,author,subject; std::vector<std::string> keywords; std::string language,created_at,modified_at,application_version; uint64_t revision_number=0; std::vector<CustomProperty> custom; bool operator==(const Metadata&o)const{return document_id==o.document_id&&title==o.title&&subject==o.subject&&author==o.author&&keywords==o.keywords&&language==o.language&&created_at==o.created_at&&modified_at==o.modified_at&&application_version==o.application_version&&revision_number==o.revision_number&&custom==o.custom;} }; }
