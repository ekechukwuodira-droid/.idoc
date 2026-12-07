// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/layout/layout_cache_runtime.hpp"

namespace idoc::layout {

std::shared_ptr<const DocumentLayoutResult> LayoutSnapshotCache::get(uint64_t generation) const { return get(generation, 0); }

std::shared_ptr<const DocumentLayoutResult> LayoutSnapshotCache::get(uint64_t generation, uint64_t viewport_key) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const Key key{generation, viewport_key};
    const auto it = map_.find(key);
    if (it == map_.end()) { ++misses_; return {}; }
    lru_.splice(lru_.begin(), lru_, it->second);
    ++hits_;
    return it->second->result;
}

void LayoutSnapshotCache::put(uint64_t generation, std::shared_ptr<const DocumentLayoutResult> result) { put(generation, 0, std::move(result)); }

void LayoutSnapshotCache::put(uint64_t generation, uint64_t viewport_key, std::shared_ptr<const DocumentLayoutResult> result) {
    if (!result) return;
    std::lock_guard<std::mutex> lock(mutex_);
    const Key key{generation, viewport_key};
    const auto it = map_.find(key);
    if (it != map_.end()) { it->second->result = std::move(result); lru_.splice(lru_.begin(), lru_, it->second); return; }
    lru_.push_front(Entry{key, std::move(result)});
    map_[key] = lru_.begin();
    while (lru_.size() > capacity_) { auto old = std::prev(lru_.end()); map_.erase(old->key); lru_.erase(old); }
}

void LayoutSnapshotCache::invalidate(uint64_t generation) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (generation == 0) { map_.clear(); lru_.clear(); return; }
    for (auto it=lru_.begin(); it!=lru_.end();) {
        if (it->key.generation == generation) { map_.erase(it->key); it=lru_.erase(it); } else ++it;
    }
}

void LayoutSnapshotCache::clear() { std::lock_guard<std::mutex> lock(mutex_); map_.clear(); lru_.clear(); hits_=misses_=0; }
uint64_t LayoutSnapshotCache::hits() const noexcept { std::lock_guard<std::mutex> lock(mutex_); return hits_; }
uint64_t LayoutSnapshotCache::misses() const noexcept { std::lock_guard<std::mutex> lock(mutex_); return misses_; }

} // namespace idoc::layout
