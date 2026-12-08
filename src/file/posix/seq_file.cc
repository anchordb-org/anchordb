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

#include "seq_file.h"
#include "anchordb/anchordb_namespace.h"
#include "file/util.h"
#include "io.h"
#include "port/port.h" // IWYU pragma: keep
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

namespace ANCHORDB_NAMESPACE {

Status PosixSeqFile::refill_buffer_() {
    if (buf_.capacity() == 0) {
        return Status::io_error(std::string_view("sequential reader: O_DIRECT bounce buffer is empty"), filename_);
    }

    // Read the block-aligned window containing offset_.
    const uint64_t aligned_offset = align_down(offset_);
    size_t got = 0;
    Status s = detail::pread(filename_, fd_, buf_.data(), buf_.capacity(), aligned_offset, &got);
    if (!s.is_ok()) { return s; }

    buf_file_offset_ = aligned_offset;
    buf_bytes_valid_ = got;
    return Status::ok();
}

void PosixSeqFile::advise_sequential_() {
    if (advised_) { return; }
    advised_ = true;
    // Best effort; ENOSYS/ENOTSUP on some kernels and filesystems.
    (void)::posix_fadvise(fd_, 0, 0, POSIX_FADV_SEQUENTIAL);
}

void PosixSeqFile::prefetch_() {
    // Warm the page cache for the next window.
    (void)::posix_fadvise(fd_, static_cast<off_t>(offset_), static_cast<off_t>(kSeqFileBufferSize),
                          POSIX_FADV_WILLNEED);
}

Status PosixSeqFile::read(size_t n, std::string_view *result, char *scratch) {
    *result = std::string_view();
    if (n == 0) { return Status::ok(); }

    if (!direct_io_) { advise_sequential_(); }

    size_t total = 0;

    while (total < n) {
        // Serve anything the bounce window already holds at offset_.
        if (offset_ >= buf_file_offset_ && offset_ < buf_file_offset_ + buf_bytes_valid_) {
            const size_t in_buf = static_cast<size_t>(offset_ - buf_file_offset_);
            const size_t take = std::min(n - total, buf_bytes_valid_ - in_buf);

            std::memcpy(scratch + total, buf_.data() + in_buf, take);
            total += take;
            offset_ += take;
            continue;
        }

        // Buffered path.
        if (!direct_io_) {
            size_t got = 0;
            Status s = detail::read(filename_, fd_, scratch + total, n - total, &got);
            if (!s.is_ok()) { return s; }

            if (got == 0) { break; } // end of file

            total += got;
            offset_ += got;
            prefetch_();
            continue;
        }

        // Direct path: read aligned requests of a full buffer or more straight
        // into the caller.
        const size_t want = n - total;
        char *const dst = scratch + total;
        if (buf_.capacity() != 0 && want >= buf_.capacity() && is_aligned(offset_) &&
            is_aligned(reinterpret_cast<uintptr_t>(dst))) {

            // O_DIRECT wants a block-multiple length.
            const size_t len = static_cast<size_t>(align_down(want));
            size_t got = 0;
            Status s = detail::pread(filename_, fd_, dst, len, offset_, &got);
            if (!s.is_ok()) { return s; }

            total += got;
            offset_ += got;
            buf_bytes_valid_ = 0;
            if (got < len) { break; } // short aligned read means end of file
            continue;
        }

        // Fallback: stage a block-aligned window through buf_ for unaligned
        // offsets/destinations and small reads.
        Status s = refill_buffer_();
        if (!s.is_ok()) { return s; }
        if (offset_ >= buf_file_offset_ + buf_bytes_valid_) { break; }
    }

    *result = std::string_view(scratch, total);
    return Status::ok();
}

Status PosixSeqFile::skip(uint64_t n) {
    offset_ += n;

    if (offset_ < buf_file_offset_ || offset_ >= buf_file_offset_ + buf_bytes_valid_) { buf_bytes_valid_ = 0; }

    if (!direct_io_) {
        // The buffered path reads through the kernel file position, so keep it in sync.
        if (::lseek(fd_, static_cast<off_t>(offset_), SEEK_SET) == static_cast<off_t>(-1)) {
            return posix_error(filename_, errno);
        }
    }

    return Status::ok();
}

} // namespace ANCHORDB_NAMESPACE
