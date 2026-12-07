// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
// Canonical logical-story identity. Wave 31.
// A Story is the editable flow container abstraction shared by the main
// document, headers/footers, table cells, notes and comments. Physical layout
// remains separate: stories own logical ContentRefs; fragments own geometry.

#include "idoc/model/content_ref.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace idoc::model {

enum class StoryKind : uint8_t {
    kSectionBody = 0,
    kSection = kSectionBody, // legacy spelling
    kHeaderDefault = 1,
    kHeaderFirst = 2,
    kHeaderEven = 3,
    kFooterDefault = 4,
    kFooterFirst = 5,
    kFooterEven = 6,
    kTableCell = 7,
    kFootnote = 8,
    kEndnote = 9,
    kComment = 10,
};

// Backward-compatible name used by cursor/editing APIs. StoryKind is now the
// canonical definition; no second enum may be introduced for story identity.
using StoryContainer = StoryKind;

struct StoryId {
    StoryKind kind = StoryKind::kSectionBody;
    std::string owner_id;

    bool operator==(const StoryId& other) const {
        return kind == other.kind && owner_id == other.owner_id;
    }
    bool operator!=(const StoryId& other) const { return !(*this == other); }
    bool empty() const { return owner_id.empty(); }
};

struct StoryIdHash {
    std::size_t operator()(const StoryId& value) const noexcept {
        const auto a = std::hash<std::string>{}(value.owner_id);
        const auto b = std::hash<unsigned>{}(static_cast<unsigned>(value.kind));
        return a ^ (b + static_cast<std::size_t>(0x9e3779b9u) + (a << 6) + (a >> 2));
    }
};

struct StoryLocation { StoryKind container=StoryKind::kSectionBody; std::string owner_id; bool operator==(const StoryLocation&o)const{return container==o.container&&owner_id==o.owner_id;} };

struct StoryDescriptor {
    StoryId id;
    const std::vector<ContentRef>* content = nullptr;
    bool editable = true;
    bool exists = false;

    bool valid() const { return exists && content != nullptr && !id.owner_id.empty(); }
};

} // namespace idoc::model

