// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once

#include "idoc/layout/line_breaker.hpp"
#include "idoc/model/paragraph.hpp"
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace idoc::layout {

// Reuses the expensive text shaping/line-breaking result for paragraphs whose
// canonical model is unchanged and whose available width is unchanged. The
// document model remains authoritative; this cache is disposable derived data.
class ParagraphLayoutCache final {
public:
    std::optional<std::vector<LineBox>> get(const model::Paragraph& paragraph,
                                            uint32_t available_width,
                                            uint64_t context_key = 0) const;
    void put(const model::Paragraph& paragraph, uint32_t available_width,
             std::vector<LineBox> lines, uint64_t context_key = 0);
    void invalidate(const std::vector<std::string>& paragraph_ids);
    void clear();
    std::size_t size() const;
    uint64_t hits() const;
    uint64_t misses() const;

private:
    struct Entry {
        model::Paragraph paragraph;
        uint32_t available_width = 0;
        uint64_t context_key = 0;
        std::vector<LineBox> lines;
    };
    mutable std::mutex mutex_;
    std::unordered_map<std::string, Entry> entries_;
    mutable uint64_t hits_ = 0;
    mutable uint64_t misses_ = 0;
};

} // namespace idoc::layout
