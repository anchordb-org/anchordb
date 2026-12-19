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

#include "anchordb/anchordb_namespace.h"
#include "anchordb/env.h"
#include "anchordb/status.h"
#include "memory/aligned_buffer.h"
#include "port/port.h" // IWYU pragma: keep
#include "util/thread_pool.h"
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <unordered_set> // IWYU pragma: keep
#include <vector>
#include <windows.h>

namespace ANCHORDB_NAMESPACE {

// Batches reads over a borrowed completion port shared by every batcher;
// falls back to the thread pool when the port is null.
class WindowsBatchReader final : public BatchReader {
  public:
    WindowsBatchReader() = delete;

    explicit WindowsBatchReader(HANDLE iocp, bool direct_io = true, size_t threads = 0);

    ~WindowsBatchReader() override;

    WindowsBatchReader(const WindowsBatchReader &) = delete;
    WindowsBatchReader &operator=(const WindowsBatchReader &) = delete;

    // Stages `op` for the next submit(). Returns false while a generation is in flight.
    bool add(const ReadOp &op) override;

    // Starts every queued read without waiting for completions.
    Status submit() override;

    // Reaps available completions; true when all are done.
    bool poll() override;

    // Blocks until all queued reads complete, then clears the queue.
    Status wait() override;

    // submit() + wait().
    Status execute() override;

  private:
    // How op `i` was actually issued.
    struct IssuedOp {
        uint64_t offset;    // aligned read offset
        size_t size;        // aligned read size
        bool bounced;       // read via bounce_, not straight into dst
        bool async = false; // issued to the completion port
    };

    struct Completion {
        size_t index;
        size_t got;
        Status s;
    };

#if HAS_IOCP
    struct OpOverlapped {
        OVERLAPPED overlapped;
        size_t index;
    };

    static_assert(offsetof(OpOverlapped, overlapped) == 0, "a completion's OVERLAPPED must lead its slot");
#endif
    void plan();
    void reset_results();
    void publish(size_t i, size_t got);
    void record_error(size_t i, const Status &s);
    Status finish();
    HANDLE handle_of(size_t i) const;
    void enqueue_sync(size_t i);

    // Reaps ready packets; true if any were processed.
    bool reap_available();

    // Drains completions posted or forwarded by other threads.
    bool reap_pool();

    // Borrowed; null means pool-only reads.
    HANDLE iocp_ = nullptr;

#if HAS_IOCP
    // Binds `handle` to the port; false if it cannot complete there.
    bool ensure_associated(HANDLE handle);

    // Starts op `i` on the port; records an error and returns false on failure.
    bool issue_async(size_t i);

    // Reaps one packet, waiting up to `timeout_ms`; true if one was consumed.
    bool reap_port(DWORD timeout_ms);

    // Drops our stale packets and forwards other batchers' packets.
    void drain_port();

    // Registers/removes this batcher's slot range for packet forwarding.
    void register_slots();
    void unregister_slots();

    // Delivers a foreign packet to its owning batcher; false if none is live.
    static bool forward_packet(const OVERLAPPED *overlapped, DWORD transferred, bool ok, DWORD error);

    // Queues a forwarded packet for the owning thread to publish.
    void deliver_port_completion(size_t index, DWORD transferred, bool ok, DWORD error);

    // Fails ops still in flight on a broken port.
    void fail_async_inflight(const Status &s);

    // Maps an OVERLAPPED to its op index, or `ops_.size()` if it is not ours.
    size_t index_of(const OVERLAPPED *overlapped) const;

    std::vector<OpOverlapped> overlapped_;
    std::unordered_set<HANDLE> associated_;
    size_t async_pending_ = 0;
    bool slots_registered_ = false;
#endif

    const bool direct_io_;
    ThreadPool thread_pool_;

    // Staged operations in add() order; drained by wait()/execute().
    std::vector<ReadOp> ops_;

    std::vector<IssuedOp> issued_;
    std::vector<AlignedBuffer> bounce_;

    std::mutex done_mu_;
    std::condition_variable done_cv_;
    std::deque<Completion> done_queue_;

    std::vector<uint8_t> completed_;
    size_t remaining_ = 0;
    bool submitted_ = false;
    Status first_error_;
};

} // namespace ANCHORDB_NAMESPACE
