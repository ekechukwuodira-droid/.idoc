// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/layout/paragraph_layout_cache.hpp"
#include <algorithm>

namespace idoc::layout {

std::optional<std::vector<LineBox>> ParagraphLayoutCache::get(const model::Paragraph& paragraph,
                                                              uint32_t available_width,
                                                              uint64_t context_key) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = entries_.find(paragraph.paragraph_id);
    if (it != entries_.end() && it->second.available_width == available_width &&
        it->second.context_key == context_key &&
        it->second.paragraph == paragraph) {
        ++hits_;
        return it->second.lines;
    }
    ++misses_;
    return std::nullopt;
}

void ParagraphLayoutCache::put(const model::Paragraph& paragraph, uint32_t available_width,
                               std::vector<LineBox> lines, uint64_t context_key) {
    std::lock_guard<std::mutex> lock(mutex_);
    entries_[paragraph.paragraph_id] = Entry{paragraph, available_width, context_key, std::move(lines)};
}

void ParagraphLayoutCache::invalidate(const std::vector<std::string>& paragraph_ids) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& id : paragraph_ids) entries_.erase(id);
}

void ParagraphLayoutCache::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    entries_.clear();
    hits_ = misses_ = 0;
}

std::size_t ParagraphLayoutCache::size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return entries_.size();
}

uint64_t ParagraphLayoutCache::hits() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return hits_;
}

uint64_t ParagraphLayoutCache::misses() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return misses_;
}

} // namespace idoc::layout
