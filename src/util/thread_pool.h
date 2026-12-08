// Copyright 2026 Tassok Imam Wasi

// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at

//     http://www.apache.org/licenses/LICENSE-2.0

// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#pragma once

#include "port/port.h" // IWYU pragma: keep
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <mutex>
#include <queue>
#include <thread>
#include <utility>
#include <vector>

#include "anchordb/anchordb_namespace.h"

namespace ANCHORDB_NAMESPACE {

// A fixed-size pool of worker threads that execute queued tasks.
// Workers are created lazily on first use and grow up to the configured ceiling.
class ThreadPool {
  public:
    static size_t default_thread_count() noexcept {
        return std::max<size_t>(1, static_cast<size_t>(std::thread::hardware_concurrency()));
    }

    explicit ThreadPool(size_t thread_count = 0)
        : max_workers_(thread_count == 0 ? default_thread_count() : thread_count), stop_(false), active_workers_(0),
          pending_tasks_(0), worker_count_(0) {}

    ThreadPool(const ThreadPool &) = delete;
    ThreadPool &operator=(const ThreadPool &) = delete;
    ThreadPool(ThreadPool &&) = delete;
    ThreadPool &operator=(ThreadPool &&) = delete;

    ~ThreadPool() { shutdown(); }

    void shutdown() noexcept {
        {
            std::lock_guard<std::mutex> lock(queue_mutex_);
            if (stop_) { return; }
            stop_.store(true, std::memory_order_relaxed);
        }
        cv_.notify_all();
        join_workers();
    }

    // Returns false if the pool is shutting down or the first worker could not
    // be created, in which case the task is rejected.
    bool enqueue(void (*task)(void *), void *arg) {
        if (task == nullptr) { return false; }
        {
            std::lock_guard<std::mutex> lock(queue_mutex_);
            if (stop_) { return false; }

            if (workers_.empty() && !spawn_worker_locked()) {
                stop_.store(true, std::memory_order_release);
                return false;
            }

            // The first task spins up the pool; a failure here rejects it.
            tasks_.push(std::move(task));
            pending_tasks_.fetch_add(1, std::memory_order_relaxed);
            grow_workers_locked();
        }
        cv_.notify_one();
        return true;
    }

    size_t thread_count() const noexcept { return worker_count_.load(std::memory_order_relaxed); }
    size_t max_thread_count() const noexcept { return max_workers_; }
    size_t active_workers() const noexcept { return active_workers_.load(std::memory_order_relaxed); }

    bool is_idle() const {
        return pending_tasks_.load(std::memory_order_relaxed) == 0 &&
               active_workers_.load(std::memory_order_relaxed) == 0;
    }

  private:
#if defined(_WIN32)
    static unsigned __stdcall worker_entry(void *arg) {
        static_cast<ThreadPool *>(arg)->worker_loop();
        return 0;
    }
#else
    static void *worker_entry(void *arg) {
        static_cast<ThreadPool *>(arg)->worker_loop();
        return nullptr;
    }
#endif

    // Creates one worker.  Caller holds queue_mutex_.
    bool spawn_worker_locked() {
        if (workers_.size() >= max_workers_) { return false; }

        ThreadHandle handle{};
        if (!thread_create(handle, &ThreadPool::worker_entry, this)) { return false; }
        workers_.push_back(handle);
        worker_count_.fetch_add(1, std::memory_order_relaxed);
        return true;
    }

    // Spawns workers until every queued task has an idle worker or the cap is
    // reached.  Caller holds queue_mutex_.
    void grow_workers_locked() {
        while (workers_.size() < max_workers_) {
            const size_t active = active_workers_.load(std::memory_order_relaxed);
            const size_t idle = workers_.size() > active ? workers_.size() - active : 0;
            if (tasks_.size() <= idle) { break; }
            if (!spawn_worker_locked()) { break; }
        }
    }

    void worker_loop() {
        while (true) {
            void (*task)(void *) = nullptr;
            void *arg = nullptr;
            {
                std::unique_lock<std::mutex> lock(queue_mutex_);
                cv_.wait(lock, [this] { return stop_ || !tasks_.empty(); });

                if (stop_ && tasks_.empty()) { return; }

                task = tasks_.front();
                tasks_.pop();

                pending_tasks_.fetch_sub(1, std::memory_order_relaxed);
                active_workers_.fetch_add(1, std::memory_order_relaxed);
            }

            task(arg);
            active_workers_.fetch_sub(1, std::memory_order_relaxed);
        }
    }

    void join_workers() noexcept {
        for (ThreadHandle handle : workers_) { thread_join(handle); }
    }

    const size_t max_workers_;
    std::vector<ThreadHandle> workers_;
    std::queue<void (*)(void *)> tasks_;
    mutable std::mutex queue_mutex_;
    std::condition_variable cv_;
    std::atomic<bool> stop_;
    std::atomic<size_t> active_workers_;
    std::atomic<size_t> pending_tasks_;
    std::atomic<size_t> worker_count_;
};

} // namespace ANCHORDB_NAMESPACE
