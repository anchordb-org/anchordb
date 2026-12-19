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
#include "file/win/io.h"
#include "memory/aligned_buffer.h"
#include "port/port.h" // IWYU pragma: keep
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>

namespace ANCHORDB_NAMESPACE {

namespace {

// How long a blocking wait parks on the port before re-checking the pool.
constexpr DWORD kIocpWaitMs = 10;

inline bool is_valid_handle(HANDLE handle) { return handle != nullptr && handle != INVALID_HANDLE_VALUE; }

#if HAS_IOCP
// Live slot ranges, so a reaper can forward a packet to its owner.
struct SlotRange {
    uintptr_t begin;
    uintptr_t end;
    WindowsBatchReader *owner;
};

std::mutex g_slot_mu;
std::vector<SlotRange> g_slot_ranges;
#endif

} // namespace

WindowsBatchReader::WindowsBatchReader(HANDLE iocp, bool direct_io, size_t threads)
    : iocp_(is_valid_handle(iocp) ? iocp : nullptr), direct_io_(direct_io), thread_pool_(threads) {}

WindowsBatchReader::~WindowsBatchReader() {
    // Wait out an in-flight generation; workers still touch our buffers.
    while (submitted_ && remaining_ > 0) {
        if (reap_available()) { continue; }
#if HAS_IOCP
        if (async_pending_ > 0) {
            reap_port(kIocpWaitMs);
            continue;
        }
#endif
        std::unique_lock<std::mutex> lk(done_mu_);
        done_cv_.wait(lk, [&] { return remaining_ == 0 || !done_queue_.empty(); });
    }

#if HAS_IOCP
    // Drain our packets, then stop accepting forwarded ones.
    if (iocp_ != nullptr) { drain_port(); }
    unregister_slots();
#endif
}

bool WindowsBatchReader::add(const ReadOp &op) {
    if (submitted_) {
        if (remaining_ != 0) { return false; }
        finish();
    }
    ops_.push_back(op);
    return true;
}

Status WindowsBatchReader::submit() {
    if (submitted_) { return first_error_; }
    if (ops_.empty()) { return Status::ok(); }

    plan();
    reset_results();
    submitted_ = true;

#if HAS_IOCP
    if (iocp_ != nullptr) {
        // Slots must stay put while packets point at them; register before issuing.
        overlapped_.assign(ops_.size(), OpOverlapped{});
        register_slots();

        for (size_t i = 0; i < ops_.size(); i++) {
            if (ops_[i].size == 0) {
                publish(i, 0);
                continue;
            }
            if (issued_[i].bounced && !bounce_[i].is_allocated()) {
                record_error(i, Status::io_error("read batcher: cannot allocate aligned buffer", kBatchContext));
                continue;
            }
            if (issued_[i].size > std::numeric_limits<DWORD>::max()) {
                // A completion port read takes a DWORD length; the pool path chunks.
                enqueue_sync(i);
                continue;
            }
            if (!ensure_associated(handle_of(i))) {
                // Not opened overlapped: use the pool.
                enqueue_sync(i);
                continue;
            }
            issue_async(i); // records a synchronous ReadFile failure itself
        }
        return first_error_;
    }
#endif

    // No port: run the reads on the pool.
    for (size_t i = 0; i < ops_.size(); i++) {
        if (ops_[i].size == 0) {
            publish(i, 0);
            continue;
        }
        enqueue_sync(i);
    }
    return first_error_;
}

bool WindowsBatchReader::poll() {
    if (ops_.empty()) { return true; }
    if (!submitted_) { submit(); }
    if (remaining_ > 0) { reap_available(); }
    return remaining_ == 0;
}

Status WindowsBatchReader::wait() {
    if (ops_.empty()) { return finish(); }
    if (!submitted_) { submit(); }

#if HAS_IOCP
    if (iocp_ != nullptr) {
        while (remaining_ > 0) {
            if (reap_available()) { continue; }
            if (async_pending_ > 0) {
                // Park on the port; the pool is picked up by the next reap.
                reap_port(kIocpWaitMs);
                continue;
            }
            std::unique_lock<std::mutex> lk(done_mu_);
            done_cv_.wait(lk, [&] { return remaining_ == 0 || !done_queue_.empty(); });
        }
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

Status WindowsBatchReader::execute() {
    submit();
    return wait();
}

void WindowsBatchReader::plan() {
    const size_t count = ops_.size();

    // Unbuffered I/O needs aligned buffers, offsets and lengths.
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

    // Reuse scratch across generations.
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

void WindowsBatchReader::reset_results() {
    completed_.assign(ops_.size(), 0);
    remaining_ = ops_.size();
    first_error_ = Status::ok();
    for (const ReadOp &op : ops_) {
        if (op.status != nullptr) { *op.status = Status::ok(); }
        if (op.bytes_read != nullptr) { *op.bytes_read = 0; }
        if (op.done != nullptr) { *op.done = false; }
    }
}

void WindowsBatchReader::publish(size_t i, size_t got) {
    const ReadOp &op = ops_[i];
    if (issued_[i].bounced) {
        // Copy out only the requested window.
        const size_t skip = static_cast<size_t>(op.offset - issued_[i].offset);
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
#if HAS_IOCP
        if (issued_[i].async) {
            issued_[i].async = false;
            if (async_pending_ > 0) { --async_pending_; }
        }
#endif
    }
}

void WindowsBatchReader::record_error(size_t i, const Status &s) {
    if (ops_[i].status != nullptr) { *ops_[i].status = s; }
    if (ops_[i].done != nullptr) { *ops_[i].done = true; }
    if (i < completed_.size() && completed_[i] == 0) {
        completed_[i] = 1;
        if (remaining_ > 0) { --remaining_; }
#if HAS_IOCP
        if (issued_[i].async) {
            issued_[i].async = false;
            if (async_pending_ > 0) { --async_pending_; }
        }
#endif
    }
    if (first_error_.is_ok()) { first_error_ = s; }
}

#if HAS_IOCP
void WindowsBatchReader::fail_async_inflight(const Status &s) {
    for (size_t i = 0; i < ops_.size(); i++) {
        if (i < completed_.size() && completed_[i] != 0) { continue; }
        if (!issued_[i].async) { continue; }

        // Cancel pending I/O before the caller frees the buffers.
        const HANDLE handle = handle_of(i);
        if (is_valid_handle(handle)) { ::CancelIoEx(handle, &overlapped_[i].overlapped); }

        record_error(i, s);
    }
    if (first_error_.is_ok()) { first_error_ = s; }
}
#endif

Status WindowsBatchReader::finish() {
    const Status result = first_error_;
#if HAS_IOCP
    // Consume late packets while the slots are still ours.
    if (iocp_ != nullptr) { drain_port(); }
    unregister_slots();
#endif
    // Drop anything forwarded just before unregister_slots().
    {
        std::lock_guard<std::mutex> lk(done_mu_);
        done_queue_.clear();
    }
    ops_.clear();
    completed_.clear();
    remaining_ = 0;
    submitted_ = false;
    first_error_ = Status::ok();
#if HAS_IOCP
    async_pending_ = 0;
#endif
    return result;
}

HANDLE WindowsBatchReader::handle_of(size_t i) const { return static_cast<HANDLE>(ops_[i].file.as_ptr()); }

void WindowsBatchReader::enqueue_sync(size_t i) {
    const HANDLE handle = handle_of(i);
    struct Task {
        WindowsBatchReader *reader;
        size_t index;
        HANDLE handle;
    };

    auto run = [](void *arg) {
        Task *task = static_cast<Task *>(arg);
        WindowsBatchReader *reader = task->reader;
        const size_t i = task->index;
        const HANDLE handle = task->handle;
        delete task;

        char *dst =
            reader->issued_[i].bounced ? reinterpret_cast<char *>(reader->bounce_[i].data()) : reader->ops_[i].dst;
        Status s;
        size_t got = 0;
        if (dst == nullptr) {
            s = Status::io_error("WindowsBatchReader: cannot allocate aligned buffer", kBatchContext);
        } else if (!is_valid_handle(handle)) {
            s = Status::io_error("WindowsBatchReader: invalid file handle", kBatchContext);
        } else {
            s = detail::pread(kBatchContext, handle, dst, reader->issued_[i].size, reader->issued_[i].offset, &got);
        }

        std::lock_guard<std::mutex> lk(reader->done_mu_);
        reader->done_queue_.push_back(Completion{i, got, s});
        reader->done_cv_.notify_one();
    };

    Task *task = new (std::nothrow) Task{this, i, handle};
    if (task == nullptr || !thread_pool_.enqueue(run, task)) {
        delete task;
        record_error(i, Status::io_error("WindowsBatchReader: cannot enqueue read", kBatchContext));
    }
}

bool WindowsBatchReader::reap_pool() {
    std::deque<Completion> drained;
    {
        std::lock_guard<std::mutex> lk(done_mu_);
        drained.swap(done_queue_);
    }
    const size_t got = drained.size();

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

bool WindowsBatchReader::reap_available() {
    bool got = false;

#if HAS_IOCP
    // Bound the drain so foreign traffic cannot monopolize this thread.
    constexpr int kMaxPortReaps = 64;
    for (int n = 0; iocp_ != nullptr && async_pending_ > 0 && n < kMaxPortReaps; n++) {
        if (!reap_port(0)) { break; }
        got = true;
    }
#endif

    got = reap_pool() || got;
    return got;
}

#if HAS_IOCP

bool WindowsBatchReader::ensure_associated(HANDLE handle) {
    if (!is_valid_handle(handle)) { return false; }
    if (associated_.find(handle) != associated_.end()) { return true; }

    // A handle can attach to one port, once.
    if (::CreateIoCompletionPort(handle, iocp_, 0, 0) == nullptr) { return false; }

    associated_.insert(handle);
    return true;
}

void WindowsBatchReader::drain_port() {
    // Zero timeout: consume only queued packets.
    for (;;) {
        DWORD transferred = 0;
        ULONG_PTR key = 0;
        OVERLAPPED *overlapped = nullptr;
        const BOOL ok = ::GetQueuedCompletionStatus(iocp_, &transferred, &key, &overlapped, 0);
        if (overlapped == nullptr) { return; } // timeout or unusable port

        // Drop our own; forward other batchers'.
        if (index_of(overlapped) >= ops_.size()) {
            forward_packet(overlapped, transferred, ok != FALSE, ok ? 0 : ::GetLastError());
        }
    }
}

void WindowsBatchReader::register_slots() {
    std::lock_guard<std::mutex> lk(g_slot_mu);
    if (slots_registered_ || overlapped_.empty()) { return; }

    const uintptr_t begin = reinterpret_cast<uintptr_t>(overlapped_.data());
    const uintptr_t end = begin + overlapped_.size() * sizeof(OpOverlapped);
    g_slot_ranges.push_back(SlotRange{begin, end, this});
    slots_registered_ = true;
}

void WindowsBatchReader::unregister_slots() {
    std::lock_guard<std::mutex> lk(g_slot_mu);
    if (!slots_registered_) { return; }

    for (auto it = g_slot_ranges.begin(); it != g_slot_ranges.end(); ++it) {
        if (it->owner != this) { continue; }
        *it = g_slot_ranges.back();
        g_slot_ranges.pop_back();
        break;
    }
    slots_registered_ = false;
}

bool WindowsBatchReader::forward_packet(const OVERLAPPED *overlapped, DWORD transferred, bool ok, DWORD error) {
    const uintptr_t address = reinterpret_cast<uintptr_t>(overlapped);

    std::lock_guard<std::mutex> lk(g_slot_mu);
    for (const SlotRange &range : g_slot_ranges) {
        if (address < range.begin || address >= range.end) { continue; }

        const size_t index = reinterpret_cast<const OpOverlapped *>(overlapped)->index;
        range.owner->deliver_port_completion(index, transferred, ok, error);
        return true;
    }
    return false;
}

void WindowsBatchReader::deliver_port_completion(size_t index, DWORD transferred, bool ok, DWORD error) {
    Completion completion{index, 0, Status::ok()};
    if (ok) {
        completion.got = static_cast<size_t>(transferred);
    } else if (error != ERROR_HANDLE_EOF) {
        // End of file is a short read, not an error.
        completion.s = win_error(kBatchContext, error);
    }

    {
        std::lock_guard<std::mutex> lk(done_mu_);
        done_queue_.push_back(std::move(completion));
    }
    done_cv_.notify_one();
}

bool WindowsBatchReader::issue_async(size_t i) {
    char *dst = issued_[i].bounced ? reinterpret_cast<char *>(bounce_[i].data()) : ops_[i].dst;
    if (dst == nullptr) {
        record_error(i, Status::io_error("read batcher: cannot allocate aligned buffer", kBatchContext));
        return false;
    }

    OpOverlapped *slot = &overlapped_[i];
    slot->index = i;
    slot->overlapped = OVERLAPPED{};
    slot->overlapped.Offset = static_cast<DWORD>(issued_[i].offset & 0xFFFFFFFFULL);
    slot->overlapped.OffsetHigh = static_cast<DWORD>((issued_[i].offset >> 32) & 0xFFFFFFFFULL);

    DWORD got = 0;
    if (!::ReadFile(handle_of(i), dst, static_cast<DWORD>(issued_[i].size), &got, &slot->overlapped)) {
        const DWORD err = ::GetLastError();
        if (err == ERROR_HANDLE_EOF) {
            // End of file is a short read, not an error.
            publish(i, 0);
            return false;
        }
        if (err != ERROR_IO_PENDING) {
            record_error(i, win_error(kBatchContext, err));
            return false;
        }
    }

    // ReadFile completed inline or is pending; the port posts either way.
    issued_[i].async = true;
    ++async_pending_;
    return true;
}

bool WindowsBatchReader::reap_port(DWORD timeout_ms) {
    DWORD transferred = 0;
    ULONG_PTR key = 0;
    OVERLAPPED *overlapped = nullptr;

    const BOOL ok = ::GetQueuedCompletionStatus(iocp_, &transferred, &key, &overlapped, timeout_ms);
    if (overlapped == nullptr) {
        if (!ok) {
            const DWORD err = ::GetLastError();
            // Timeout is normal; the caller re-checks.
            if (err == WAIT_TIMEOUT) { return false; }
            fail_async_inflight(win_error(kBatchContext, err));
            return true;
        }
        return false;
    }

    const DWORD error = ok ? 0 : ::GetLastError();
    const size_t i = index_of(overlapped);
    if (i >= ops_.size()) {
        // Not ours: forward to its owner.
        forward_packet(overlapped, transferred, ok != FALSE, error);
        return true;
    }

    // Ignore stray or already-counted completions.
    if (completed_[i] != 0) { return true; }

    if (ok) {
        publish(i, static_cast<size_t>(transferred));
    } else {
        if (error == ERROR_HANDLE_EOF) {
            publish(i, 0);
        } else {
            record_error(i, win_error(kBatchContext, error));
        }
    }
    return true;
}

size_t WindowsBatchReader::index_of(const OVERLAPPED *overlapped) const {
    const uintptr_t address = reinterpret_cast<uintptr_t>(overlapped);
    const uintptr_t begin = reinterpret_cast<uintptr_t>(overlapped_.data());
    const uintptr_t end = begin + overlapped_.size() * sizeof(OpOverlapped);
    if (address < begin || address >= end) { return ops_.size(); }

    return reinterpret_cast<const OpOverlapped *>(overlapped)->index;
}

#endif

} // namespace ANCHORDB_NAMESPACE
