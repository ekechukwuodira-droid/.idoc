// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/layout/layout_scheduler.hpp"
#include <condition_variable>
#include <thread>

namespace idoc::layout {
struct LayoutScheduler::State {
    mutable std::mutex mutex;
    std::condition_variable cv;
    std::atomic<uint64_t> serial{0};
    std::atomic<uint32_t> active_jobs{0};
    std::atomic_bool shutting_down{false};
    std::shared_ptr<std::atomic_bool> current_cancel;
};

LayoutScheduler::LayoutScheduler() : state_(std::make_shared<State>()) {}

LayoutScheduler::~LayoutScheduler() {
    auto state = state_;
    state->shutting_down.store(true, std::memory_order_release);
    state->serial.fetch_add(1, std::memory_order_acq_rel);
    { std::lock_guard<std::mutex> lock(state->mutex); if (state->current_cancel) state->current_cancel->store(true, std::memory_order_release); }
    state->cv.notify_all();
    std::unique_lock<std::mutex> lock(state->mutex);
    state->cv.wait(lock, [&] { return state->active_jobs.load(std::memory_order_acquire) == 0; });
}

uint64_t LayoutScheduler::request(uint64_t generation, Job job, Completion completion) {
    if (!job) return 0;
    auto state = state_;
    const uint64_t serial = state->serial.fetch_add(1, std::memory_order_acq_rel) + 1;
    // Cancellation is per request. The previous implementation reused one
    // atomic token and reset it for the new request, which allowed an older
    // worker to observe false again and continue after it had been superseded.
    auto cancelled = std::make_shared<std::atomic_bool>(false);
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        if (state->current_cancel) state->current_cancel->store(true, std::memory_order_release);
        state->current_cancel = cancelled;
    }
    state->active_jobs.fetch_add(1, std::memory_order_acq_rel);

    std::thread([state, cancelled, generation, serial, job = std::move(job), completion = std::move(completion)]() mutable {
        try {
            auto result = job(*cancelled);
            if (!cancelled->load(std::memory_order_acquire) &&
                !state->shutting_down.load(std::memory_order_acquire) &&
                state->serial.load(std::memory_order_acquire) == serial && completion) {
                completion(generation, std::move(result));
            }
        } catch (...) {
            // A failed background layout is discarded. The caller can issue a
            // new generation; exceptions never escape the worker thread.
        }
        state->active_jobs.fetch_sub(1, std::memory_order_acq_rel);
        state->cv.notify_all();
    }).detach();

    // Keep the token alive until the worker finishes. Cancellation of older
    // jobs is represented by advancing serial; jobs that support cooperative
    // cancellation can also observe their own token when the caller extends
    // this class in future versions.
    return serial;
}

void LayoutScheduler::cancel() {
    state_->serial.fetch_add(1, std::memory_order_acq_rel);
    std::lock_guard<std::mutex> lock(state_->mutex);
    if (state_->current_cancel) state_->current_cancel->store(true, std::memory_order_release);
}

bool LayoutScheduler::busy() const noexcept {
    return state_->active_jobs.load(std::memory_order_acquire) != 0;
}

uint64_t LayoutScheduler::latest_request() const noexcept {
    return state_->serial.load(std::memory_order_acquire);
}

} // namespace idoc::layout
