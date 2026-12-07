// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include "idoc/layout/layout_engine.hpp"
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <list>
#include <unordered_map>

namespace idoc::layout {

// Thread-safe derived-layout cache. The document model remains authoritative;
// this cache can be discarded at any time without affecting the document.
class LayoutSnapshotCache final {
public:
    explicit LayoutSnapshotCache(std::size_t capacity = 8) : capacity_(capacity ? capacity : 1) {}
    LayoutSnapshotCache(const LayoutSnapshotCache&) = delete;
    LayoutSnapshotCache& operator=(const LayoutSnapshotCache&) = delete;

    std::shared_ptr<const DocumentLayoutResult> get(uint64_t generation) const;
    std::shared_ptr<const DocumentLayoutResult> get(uint64_t generation, uint64_t viewport_key) const;
    void put(uint64_t generation, std::shared_ptr<const DocumentLayoutResult> result);
    void put(uint64_t generation, uint64_t viewport_key, std::shared_ptr<const DocumentLayoutResult> result);
    void invalidate(uint64_t generation = 0);
    void clear();
    uint64_t hits() const noexcept;
    uint64_t misses() const noexcept;

private:
    struct Key { uint64_t generation=0; uint64_t viewport_key=0; bool operator==(const Key& o) const noexcept { return generation==o.generation && viewport_key==o.viewport_key; } };
    struct KeyHash { size_t operator()(const Key& k) const noexcept { uint64_t h=k.generation^(k.viewport_key+0x9e3779b97f4a7c15ULL+(k.generation<<6)+(k.generation>>2)); return static_cast<size_t>(h^(h>>32)); } };
    struct Entry { Key key; std::shared_ptr<const DocumentLayoutResult> result; };
    mutable std::mutex mutex_;
    mutable uint64_t hits_ = 0;
    mutable uint64_t misses_ = 0;
    std::size_t capacity_ = 8;
    mutable std::list<Entry> lru_;
    mutable std::unordered_map<Key, std::list<Entry>::iterator, KeyHash> map_;
};

} // namespace idoc::layout
