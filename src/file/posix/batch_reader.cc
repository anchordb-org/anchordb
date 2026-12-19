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

#include "batch_reader.h"
#include "anchordb/anchordb_namespace.h"
#include "anchordb/env.h"
#include "anchordb/status.h"
#include "file/util.h"
#include "io.h"
#include "memory/aligned_buffer.h"
#include "port/port.h" // IWYU pragma: keep
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <utility>

namespace ANCHORDB_NAMESPACE {

#if HAS_IO_URING
namespace {

inline int submit_queued(struct io_uring *ring) {
    int ret = 0;
    do { ret = io_uring_submit(ring); } while (ret == -EINTR);
    return ret;
}

} // namespace
#endif

PosixBatchReader::~PosixBatchReader() {
    if (submitted_) { wait(); }
}

bool PosixBatchReader::add(const ReadOp &op) {
    if (submitted_) {
        if (remaining_ != 0) { return false; }
        finish();
    }
    ops_.push_back(op);
    return true;
}

Status PosixBatchReader::submit() {
    if (submitted_) { return first_error_; }
    if (ops_.empty()) { return Status::ok(); }

    plan();
    reset_results();
    submitted_ = true;

#if HAS_IO_URING
    if (ring_ != nullptr) {
        size_t prepared = 0;
        Status s = queue_submissions(&prepared);
        if (s.is_ok()) {
            int ret = submit_queued(ring_);
            if (ret < 0) { s = posix_error(kBatchContext, -ret); }
        }
        if (!s.is_ok()) {
            // Ops past `prepared` were never handed to the kernel.
            for (size_t i = prepared; i < ops_.size(); i++) {
                if (completed_[i] == 0) { record_error(i, s); }
            }
            // Finish the reads that did reach it before returning: the caller may free
            // their buffers as soon as this batch is reported on.
            Status drained = drain_ring();
            if (!drained.is_ok()) { fail_unfinished(drained); }
        }
        return first_error_;
    }
#endif

    // No ring: run the reads on the pool.
    for (size_t i = 0; i < ops_.size(); i++) {
        if (ops_[i].size == 0) {
            publish(i, 0);
            continue;
        }
        auto task = [](void *arg) {
            auto *ctx = static_cast<std::pair<PosixBatchReader *, size_t> *>(arg);
            PosixBatchReader *self = ctx->first;
            const size_t i = ctx->second;
            delete ctx;

            char *dst = self->issued_[i].bounced ? self->bounce_[i].data() : self->ops_[i].dst;
            Status s;
            size_t got = 0;
            if (dst == nullptr) {
                s = Status::io_error("read batcher: cannot allocate aligned buffer", kBatchContext);
            } else {
                s = detail::pread(kBatchContext, self->ops_[i].file.as_fd(), dst, self->issued_[i].size,
                                  self->issued_[i].offset, &got);
            }

            std::lock_guard<std::mutex> lk(self->done_mu_);
            self->done_queue_.push_back(Completion{i, got, s});
            self->done_cv_.notify_one();
        };

        auto *ctx = new (std::nothrow) std::pair<PosixBatchReader *, size_t>(this, i);
        if (ctx == nullptr || !thread_pool_.enqueue(task, ctx)) {
            delete ctx;
            record_error(i, Status::io_error("read batcher: cannot enqueue read", kBatchContext));
        }
    }
    return first_error_;
}

bool PosixBatchReader::poll() {
    if (ops_.empty()) { return true; }
    if (!submitted_) { submit(); }
    if (remaining_ > 0) { reap_available(); }
    return remaining_ == 0;
}

Status PosixBatchReader::wait() {
    if (ops_.empty()) { return finish(); }
    if (!submitted_) { submit(); }

#if HAS_IO_URING
    if (ring_ != nullptr) {
        Status s = drain_ring();
        if (!s.is_ok()) { fail_unfinished(s); }
        return finish();
    }
#endif

    while (remaining_ > 0) {
        if (reap_available()) { continue; }
        std::unique_lock<std::mutex> lk(done_mu_);
        done_cv_.wait(lk, [&] { return remaining_ == 0 || !done_queue_.empty(); });
    }
    return finish();
}

Status PosixBatchReader::execute() {
    submit();
    return wait();
}

void PosixBatchReader::plan() {
    const size_t count = ops_.size();

    // O_DIRECT needs block-aligned buffers, offsets and lengths, so re-align the bounce when destination isn't aligned
    issued_.clear();
    issued_.reserve(count);
    for (const ReadOp &op : ops_) {
        IssuedOp issued{op.offset, op.size, false};
        if (direct_io_ && op.size != 0) {
            issued.offset = align_down(op.offset);
            issued.size = static_cast<size_t>(align_up(op.offset + op.size) - issued.offset);
            issued.bounced = op.dst == nullptr || !is_aligned(reinterpret_cast<uintptr_t>(op.dst)) ||
                             issued.offset != op.offset || issued.size != op.size;
        }
        issued_.push_back(issued);
    }

    // Reuse scratch across generations; a failed grow leaves the buffer unallocated for submit() to report.
    for (size_t i = 0; i < count; i++) {
        if (!issued_[i].bounced) { continue; }
        if (bounce_.size() <= i) { bounce_.resize(i + 1); }

        const size_t needed = issued_[i].size;
        if (bounce_[i].capacity() < needed) {
            if (!bounce_[i].re_allocate(needed)) { bounce_[i] = AlignedBuffer(); }
        } else if (needed > 0 && bounce_[i].capacity() > kMaxBounceRetention * needed) {
            bounce_[i].re_allocate(needed);
        }
    }
}

void PosixBatchReader::reset_results() {
    completed_.assign(ops_.size(), 0);
    remaining_ = ops_.size();
    first_error_ = Status::ok();
    for (const ReadOp &op : ops_) {
        if (op.status != nullptr) { *op.status = Status::ok(); }
        if (op.bytes_read != nullptr) { *op.bytes_read = 0; }
        if (op.done != nullptr) { *op.done = false; }
    }
}

void PosixBatchReader::publish(size_t i, size_t got) {
    const ReadOp &op = ops_[i];
    if (issued_[i].bounced) {
        // The bounce buffer holds whole blocks; copy out only the requested window.
        const size_t skip = op.offset - issued_[i].offset;
        const size_t payload = got > skip ? std::min(got - skip, op.size) : 0;
        if (payload > 0 && op.dst != nullptr) { std::memcpy(op.dst, bounce_[i].data() + skip, payload); }
        if (op.bytes_read != nullptr) { *op.bytes_read = payload; }
    } else if (op.bytes_read != nullptr) {
        *op.bytes_read = got;
    }

    if (op.done != nullptr) { *op.done = true; }
    if (i < completed_.size() && completed_[i] == 0) {
        completed_[i] = 1;
        if (remaining_ > 0) { --remaining_; }
    }
}

void PosixBatchReader::record_error(size_t i, const Status &s) {
    if (ops_[i].status != nullptr) { *ops_[i].status = s; }
    if (ops_[i].done != nullptr) { *ops_[i].done = true; }
    if (i < completed_.size() && completed_[i] == 0) {
        completed_[i] = 1;
        if (remaining_ > 0) { --remaining_; }
    }
    if (first_error_.is_ok()) { first_error_ = s; }
}

void PosixBatchReader::fail_unfinished(const Status &s) {
    for (size_t i = 0; i < ops_.size(); i++) {
        if (i < completed_.size() && completed_[i] != 0) { continue; }
        record_error(i, s);
    }
    remaining_ = 0;
    if (first_error_.is_ok()) { first_error_ = s; }
}

Status PosixBatchReader::finish() {
    const Status result = first_error_;
    ops_.clear();
    completed_.clear();
    remaining_ = 0;
    submitted_ = false;
    first_error_ = Status::ok();
    return result;
}

#if HAS_IO_URING
Status PosixBatchReader::queue_submissions(size_t *prepared_out) {
    const size_t total = ops_.size();
    size_t prepared = 0;

    // Queue every op, submitting early when the ring is full. early submit never truncates the batch
    while (prepared < total) {
        // A zero-byte read has nothing for the kernel to do.
        if (ops_[prepared].size == 0) {
            publish(prepared, 0);
            ++prepared;
            continue;
        }
        if (issued_[prepared].bounced && !bounce_[prepared].is_allocated()) {
            record_error(prepared, Status::io_error("read batcher: cannot allocate aligned buffer", kBatchContext));
            ++prepared;
            continue;
        }

        struct io_uring_sqe *sqe = io_uring_get_sqe(ring_);
        if (sqe == nullptr) {
            int ret = submit_queued(ring_);
            if (ret < 0) {
                if (prepared_out != nullptr) { *prepared_out = prepared; }
                return posix_error(kBatchContext, -ret);
            }
            continue;
        }

        char *dst = issued_[prepared].bounced ? bounce_[prepared].data() : ops_[prepared].dst;

        io_uring_prep_read(sqe, ops_[prepared].file.as_fd(), dst, issued_[prepared].size, issued_[prepared].offset);
        // user_data only maps the CQE back to its op.
        io_uring_sqe_set_data(sqe, reinterpret_cast<void *>(static_cast<uintptr_t>(prepared)));
        ++prepared;
    }

    if (prepared_out != nullptr) { *prepared_out = prepared; }
    return Status::ok();
}

Status PosixBatchReader::drain_ring() {
    while (remaining_ > 0) {
        if (reap_available()) { continue; }

        int ret = 0;
        do { ret = io_uring_submit_and_wait(ring_, static_cast<unsigned>(remaining_)); } while (ret == -EINTR);

        if (ret < 0) { return posix_error(kBatchContext, -ret); }
    }
    return Status::ok();
}
#endif

bool PosixBatchReader::reap_available() {
    size_t got = 0;

#if HAS_IO_URING
    if (ring_ != nullptr) {
        struct io_uring_cqe *cqes[kMaxReapBatch];
        got = io_uring_peek_batch_cqe(ring_, cqes, kMaxReapBatch);

        for (unsigned k = 0; k < got; k++) {
            struct io_uring_cqe *cqe = cqes[k];
            const size_t index = reinterpret_cast<uintptr_t>(io_uring_cqe_get_data(cqe));
            const int res = cqe->res;
            io_uring_cqe_seen(ring_, cqe);

            // Ignore stray or already-counted CQEs.
            if (index >= ops_.size() || completed_[index] != 0) { continue; }
            if (res < 0) {
                record_error(index, posix_error(kBatchContext, -res));
            } else {
                publish(index, static_cast<size_t>(res));
            }
        }
        return got > 0;
    }
#endif

    std::deque<Completion> drained;
    {
        std::lock_guard<std::mutex> lk(done_mu_);
        drained.swap(done_queue_);
    }
    got = drained.size();

    for (const Completion &c : drained) {
        if (c.index >= ops_.size() || completed_[c.index] != 0) { continue; }
        if (!c.s.is_ok()) {
            record_error(c.index, c.s);
        } else {
            publish(c.index, c.got);
        }
    }
    return got > 0;
}

} // namespace ANCHORDB_NAMESPACE
