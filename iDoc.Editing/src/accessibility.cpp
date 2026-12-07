// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/model/accessibility.hpp"
#include <algorithm>

namespace idoc::model {

static bool valid_utf8(const std::string& s) {
    unsigned remaining = 0;
    for (unsigned char c : s) {
        if (remaining) {
            if ((c & 0xC0u) != 0x80u) return false;
            --remaining;
        } else if (c <= 0x7Fu) {
        } else if ((c & 0xE0u) == 0xC0u) remaining = 1;
        else if ((c & 0xF0u) == 0xE0u) remaining = 2;
        else if ((c & 0xF8u) == 0xF0u) remaining = 3;
        else return false;
    }
    return remaining == 0;
}

bool accessibility_snapshot_is_valid(const AccessibilitySnapshot& snapshot) {
    if (!valid_utf8(snapshot.focused_id)) return false;
    for (const auto& node : snapshot.nodes) {
        if (node.id.empty() || !valid_utf8(node.id) || !valid_utf8(node.name) || !valid_utf8(node.value)) return false;
        if (node.level > 32) return false;
        if (node.role == AccessibilityRole::Heading && node.level == 0) return false;
        for (const auto& child : node.children) {
            if (child.empty()) return false;
            if (std::none_of(snapshot.nodes.begin(), snapshot.nodes.end(), [&](const auto& n) { return n.id == child; })) return false;
        }
    }
    return true;
}

} // namespace idoc::model
