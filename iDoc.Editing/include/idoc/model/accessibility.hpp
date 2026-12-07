// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace idoc::model {

enum class AccessibilityRole : uint8_t { Document, Heading, Paragraph, Table, TableRow, TableCell, Image, Link, Comment, Note };

struct AccessibilityNode {
    std::string id;
    AccessibilityRole role = AccessibilityRole::Paragraph;
    std::string name;
    std::string value;
    uint32_t level = 0;
    bool focusable = false;
    bool expanded = false;
    std::vector<std::string> children;
};

struct AccessibilitySnapshot {
    uint64_t generation = 0;
    std::vector<AccessibilityNode> nodes;
    std::string focused_id;

    const AccessibilityNode* find(const std::string& id) const {
        for (const auto& n : nodes) if (n.id == id) return &n;
        return nullptr;
    }
};

} // namespace idoc::model

namespace idoc::model {
bool accessibility_snapshot_is_valid(const AccessibilitySnapshot& snapshot);
}
