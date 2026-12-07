// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include <unordered_map>
#include <limits>

namespace idoc::layout {

// Stable semantic categories used by the layout pipeline. These are deliberately
// independent of rendering CommandKind values: layout identity must survive
// display-list rebuilding and renderer changes.
enum class FlowKind : uint8_t {
    Unknown = 0,
    Document,
    Section,
    Paragraph,
    Table,
    TableRow,
    TableCell,
    TextRun,
    Object,
    Note
};

struct LayoutObjectId {
    std::string source_id;
    FlowKind kind = FlowKind::Unknown;

    bool empty() const noexcept { return source_id.empty(); }

    friend bool operator==(const LayoutObjectId& a, const LayoutObjectId& b) noexcept {
        return a.kind == b.kind && a.source_id == b.source_id;
    }
    friend bool operator!=(const LayoutObjectId& a, const LayoutObjectId& b) noexcept {
        return !(a == b);
    }
};

// A fragment identifies one physical manifestation of a logical layout object.
// fragment_index is stable within one layout result and is intentionally not a
// page number: one object can move pages without changing its logical identity.
struct LayoutFragmentId {
    LayoutObjectId object;
    uint32_t fragment_index = 0;

    bool empty() const noexcept { return object.empty(); }
};

// Recursive continuation state. It is shared by flow/table fragmentation so a
// nested object can carry its own continuation without forcing the parent
// paginator to flatten or restart it.
struct LayoutContinuation {
    FlowKind kind = FlowKind::Unknown;
    LayoutObjectId object;
    uint32_t fragment_index = 0;
    uint64_t next_index = 0;
    std::shared_ptr<LayoutContinuation> child;

    bool valid() const noexcept { return !object.empty(); }
};

// Common identity carried by every future flow/layout node. The current engine
// keeps the source id alongside it for compatibility with existing APIs.
struct FlowNode {
    LayoutObjectId id;
    FlowKind kind = FlowKind::Unknown;

    FlowNode() = default;
    FlowNode(std::string source_id, FlowKind node_kind)
        : id{std::move(source_id), node_kind}, kind(node_kind) {}
};


struct FragmentRect {
    int32_t x_twips = 0;
    int32_t y_twips = 0;
    uint32_t width_twips = 0;
    uint32_t height_twips = 0;
};

enum class FragmentRole : uint8_t {
    Page = 0,
    ParagraphLine,
    Table,
    TableRow,
    TableCell,
    NoteLine,
    Object
};

// Physical layout tree. Logical document objects may produce multiple physical
// fragments; the tree records containment and continuation without changing
// the canonical document model.
struct PhysicalLayoutFragment {
    LayoutFragmentId id;
    FragmentRole role = FragmentRole::Page;
    FragmentRect rect{};
    uint32_t page = 1;
    uint32_t parent = UINT32_MAX;
    bool continues_from_previous = false;
    bool continues_after = false;
    std::vector<uint32_t> children;
};

struct LayoutFragmentTree {
    std::vector<PhysicalLayoutFragment> nodes;
    std::vector<uint32_t> page_roots;
    std::unordered_map<std::string, uint32_t> by_key;

    void clear() { nodes.clear(); page_roots.clear(); by_key.clear(); }
    bool empty() const noexcept { return nodes.empty(); }
};


} // namespace idoc::layout
