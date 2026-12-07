// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include <cstdint>
#include <string>
namespace idoc::model { enum class ContentType:uint8_t{kParagraph=0,kTable=1}; struct ContentRef { ContentType type=ContentType::kParagraph; std::string content_id; bool operator==(const ContentRef&o)const{return type==o.type&&content_id==o.content_id;} }; }
