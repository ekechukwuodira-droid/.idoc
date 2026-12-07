// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include "idoc/render/display_list.hpp"
#include <cstdint>
#include <list>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace idoc::render {

struct ViewportKey { uint64_t generation=0; uint32_t first_page=0; uint32_t last_page=0; uint32_t zoom_milli=1000; bool operator==(const ViewportKey&o)const{return generation==o.generation&&first_page==o.first_page&&last_page==o.last_page&&zoom_milli==o.zoom_milli;} };
struct ViewportKeyHash { size_t operator()(const ViewportKey&k)const noexcept { uint64_t h=k.generation; h^=(uint64_t)k.first_page<<17; h^=(uint64_t)k.last_page<<33; h^=(uint64_t)k.zoom_milli<<49; return (size_t)(h^(h>>32)); } };

class DisplayListCache final {
public:
    explicit DisplayListCache(size_t capacity=8):capacity_(capacity?capacity:1){}
    std::shared_ptr<const DisplayList> get(const ViewportKey& key);
    void put(const ViewportKey& key,std::shared_ptr<const DisplayList> value);
    void invalidate_generation(uint64_t generation);
    void clear();
    uint64_t hits() const noexcept; uint64_t misses() const noexcept;
private:
    void trim_locked();
    struct Entry { ViewportKey key; std::shared_ptr<const DisplayList> value; };
    size_t capacity_; mutable std::mutex mutex_; std::list<Entry> lru_; std::unordered_map<ViewportKey,std::list<Entry>::iterator,ViewportKeyHash> map_; uint64_t hits_=0,misses_=0;
};

} // namespace idoc::render
