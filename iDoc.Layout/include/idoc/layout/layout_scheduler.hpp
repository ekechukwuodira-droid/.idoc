// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include "idoc/layout/layout_engine.hpp"
#include <atomic>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <mutex>

namespace idoc::layout {

// Single-flight background layout scheduler. A newer request supersedes an
// older one; callers must still validate the returned generation before using it.
class LayoutScheduler final {
public:
    using Job = std::function<DocumentLayoutResult(const std::atomic_bool& cancelled)>;
    using Completion = std::function<void(uint64_t generation, DocumentLayoutResult)>;

    LayoutScheduler();
    ~LayoutScheduler();
    LayoutScheduler(const LayoutScheduler&) = delete;
    LayoutScheduler& operator=(const LayoutScheduler&) = delete;

    uint64_t request(uint64_t generation, Job job, Completion completion = {});
    void cancel();
    bool busy() const noexcept;
    uint64_t latest_request() const noexcept;

private:
    struct State;
    std::shared_ptr<State> state_;
};

} // namespace idoc::layout
