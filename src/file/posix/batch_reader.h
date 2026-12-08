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
#include "port/port.h" // IWYU pragma: keep
#include "util/aligned_buffer.h"
#include "util/thread_pool.h"
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <vector>

#if defined(__linux__) && HAS_IO_URING
    #include <liburing.h>
#endif

struct io_uring;

namespace ANCHORDB_NAMESPACE {

// Batches reads over a borrowed io_uring ring,
// falling back to threaded pread(2) when the ring is null or io_uring is unavailable.
// Destruction waits out a generation still in flight.
class PosixBatchReader final : public BatchReader {
  public:
    PosixBatchReader() = delete;

    explicit PosixBatchReader(struct io_uring *ring, bool direct_io = true, size_t threads = 0)
        : ring_(ring), direct_io_(direct_io), thread_pool_(threads) {}

    ~PosixBatchReader() override;

    PosixBatchReader(const PosixBatchReader &) = delete;
    PosixBatchReader &operator=(const PosixBatchReader &) = delete;

    // Stages `op` for the next submit(). Returns false while a generation is in flight.
    bool add(const ReadOp &op) override;

    // Starts every queued read without waiting for completions.  A batch the ring
    // refuses is reported only after the reads already handed to the kernel have
    // finished, so no buffer is left with a read in flight.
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
        uint64_t offset; // aligned read offset
        size_t size;     // aligned read size
        bool bounced;    // read via bounce_, not straight into dst
    };

    struct Completion {
        size_t index;
        size_t got;
        Status s;
    };

    // Works out how each op is issued and sizes the bounce buffers.
    void plan();

    // Clears per-op results for a new generation.
    void reset_results();

    // Records the outcome of op `i`: `got` bytes landed in its issued buffer.
    void publish(size_t i, size_t got);
    void record_error(size_t i, const Status &s);

    // Fails every op that has not completed yet with `s`.
    void fail_unfinished(const Status &s);

    // Clears the generation and returns its first error.
    Status finish();

#if HAS_IO_URING
    // Queues an SQE for every op, submitting early when the ring fills.
    //  On failure, `prepared` is set to how many ops were handled (queued or already failed);
    // the rest never reached the kernel.
    Status queue_submissions(size_t *prepared);

    // Reaps until every read that reached the kernel has completed; fails only when
    // the ring itself is unusable.
    Status drain_ring();
#endif

    // Consumes completions available right now from either the ring or the fallback pool;
    // true if any were processed.
    bool reap_available();

    struct io_uring *const ring_;
    const bool direct_io_;
    ThreadPool thread_pool_;

    // Staged operations in add() order; drained by wait()/execute().
    std::vector<ReadOp> ops_;

    // Scratch reused across generations.
    // Bounce buffers grow as needed and shrink when a generation needs far less than they hold.
    std::vector<IssuedOp> issued_;
    std::vector<AlignedBuffer> bounce_;

    std::mutex done_mu_;
    std::condition_variable done_cv_;
    std::deque<Completion> done_queue_;

    // Per-op done flags, parallel to ops_, so a reaped CQE is counted once.
    std::vector<uint8_t> completed_;
    size_t remaining_ = 0;
    bool submitted_ = false;
    Status first_error_;
};

} // namespace ANCHORDB_NAMESPACE
