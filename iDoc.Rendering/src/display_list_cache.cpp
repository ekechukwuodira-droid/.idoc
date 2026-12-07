// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/render/display_list_cache.hpp"

namespace idoc::render {

std::shared_ptr<const DisplayList> DisplayListCache::get(const ViewportKey& key) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = map_.find(key);
    if (it == map_.end()) { ++misses_; return {}; }
    lru_.splice(lru_.begin(), lru_, it->second);
    ++hits_;
    return it->second->value;
}

void DisplayListCache::put(const ViewportKey& key, std::shared_ptr<const DisplayList> value) {
    if (!value) return;
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = map_.find(key);
    if (it != map_.end()) {
        it->second->value = std::move(value);
        lru_.splice(lru_.begin(), lru_, it->second);
        return;
    }
    lru_.push_front(Entry{key, std::move(value)});
    map_[key] = lru_.begin();
    trim_locked();
}

void DisplayListCache::trim_locked() {
    while (lru_.size() > capacity_) {
        auto it = std::prev(lru_.end());
        map_.erase(it->key);
        lru_.erase(it);
    }
}

void DisplayListCache::invalidate_generation(uint64_t generation) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto it = lru_.begin(); it != lru_.end();) {
        if (it->key.generation < generation) { map_.erase(it->key); it = lru_.erase(it); }
        else ++it;
    }
}

void DisplayListCache::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    map_.clear(); lru_.clear(); hits_ = misses_ = 0;
}

uint64_t DisplayListCache::hits() const noexcept { std::lock_guard<std::mutex> lock(mutex_); return hits_; }
uint64_t DisplayListCache::misses() const noexcept { std::lock_guard<std::mutex> lock(mutex_); return misses_; }

} // namespace idoc::render
