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

#include "writable_file.h"
#include "anchordb/anchordb_namespace.h"
#include "file/util.h"
#include "io.h"
#include "port/port.h" // IWYU pragma: keep
#include <fcntl.h>
#include <unistd.h>

namespace ANCHORDB_NAMESPACE {

Status PosixWritableFile::write_at_(const char *src, size_t len, uint64_t offset) {
    return detail::pwrite(filename_, fd_, src, len, offset);
}

Status PosixWritableFile::append(std::string_view data) {
    const char *src = data.data();
    size_t left = data.size();

    while (left > 0) {
        if (direct_io_ && buf_.current_size() == 0) {
            bool is_src_aligned = is_aligned(reinterpret_cast<uintptr_t>(src));
            bool is_offset_aligned = is_aligned(filesize_);
            bool is_len_aligned = is_aligned(left);

            if (is_src_aligned && is_offset_aligned && is_len_aligned) {
                Status s = write_at_(src, left, filesize_);
                if (!s.is_ok()) return s;
                filesize_ += left;
                buf_offset_ = filesize_;
                return Status::ok();
            }
        }

        size_t written = buf_.append(src, left);
        src += written;
        left -= written;
        filesize_ += written;

        if (buf_.current_size() == buf_.capacity()) {
            Status s = flush_buffer();
            if (!s.is_ok()) return s;
        }
    }

    return Status::ok();
}

Status PosixWritableFile::close() {
    Status s = flush_buffer();

    if (direct_io_ && s.is_ok() && fd_ >= 0) {
        if (::ftruncate(fd_, filesize_) < 0) { s = posix_error(filename_, errno); }
    }

    if (fd_ >= 0) {
        const int fd = fd_;
        fd_ = -1;
        if (::close(fd) < 0 && s.is_ok()) { s = posix_error(filename_, errno); }
    }

    return s;
}

Status PosixWritableFile::sync() {
    Status s = flush_buffer();
    if (!s.is_ok()) return s;
    if (fd_ < 0) { return posix_error(filename_, EBADF); }

    if (::fdatasync(fd_) < 0) { return posix_error(filename_, errno); }

    return Status::ok();
}

Status PosixWritableFile::flush_buffer() {
    if (buf_.current_size() == 0) return Status::ok();

    const size_t logical_bytes = buf_.current_size();

    if (!direct_io_) {
        Status s = write_at_(reinterpret_cast<char *>(buf_.data()), logical_bytes, buf_offset_);
        if (!s.is_ok()) return s;
        buf_.clear();
        buf_offset_ = filesize_;
        return Status::ok();
    }

    // O_DIRECT needs an aligned offset and length. An unaligned starting offset (appending to an existing file)
    // is handled with read-modify-write.
    const char *written = reinterpret_cast<const char *>(buf_.data());
    uint64_t write_offset = buf_offset_;
    size_t write_len = logical_bytes;
    AlignedBuffer lead_block;

    if (!is_aligned(buf_offset_)) {
        const uint64_t aligned_start = align_down(buf_offset_);
        const size_t leading = static_cast<size_t>(buf_offset_ - aligned_start);
        const size_t total = static_cast<size_t>(align_up(leading + logical_bytes));

        lead_block = AlignedBuffer(total, kDirectIoAlignment);
        if (!lead_block.is_allocated()) {
            return Status::io_error(
                std::string_view("PosixWritableFile: failed to allocate aligned buffer for O_DIRECT write"));
        }

        size_t got = 0;
        Status s =
            detail::pread(filename_, fd_, reinterpret_cast<char *>(lead_block.data()), total, aligned_start, &got);
        if (!s.is_ok()) return s;
        if (got < total) { std::memset(lead_block.data() + got, 0, total - got); }
        std::memcpy(lead_block.data() + leading, buf_.data(), logical_bytes);
        std::memset(lead_block.data() + leading + logical_bytes, 0, total - leading - logical_bytes);

        s = write_at_(reinterpret_cast<char *>(lead_block.data()), total, aligned_start);
        if (!s.is_ok()) return s;
        written = reinterpret_cast<char *>(lead_block.data()) + leading;
        write_offset = aligned_start;
        write_len = total;
    } else {
        const size_t padded = static_cast<size_t>(align_up(logical_bytes));
        std::memset(buf_.data() + logical_bytes, 0, padded - logical_bytes);
        Status s = write_at_(reinterpret_cast<char *>(buf_.data()), padded, buf_offset_);
        if (!s.is_ok()) return s;
        write_len = padded;
    }

    // The aligned write may have added padding past the logical size; trim it.
    if (write_offset + write_len > filesize_) {
        if (::ftruncate(fd_, static_cast<off_t>(filesize_)) < 0) { return posix_error(filename_, errno); }
    }

    // Keep the sub-block tail so the next flush can rewrite it at an aligned offset.
    const size_t tail = static_cast<size_t>(filesize_ % kDirectIoAlignment);
    if (tail != 0) {
        std::memmove(buf_.data(), written + (logical_bytes - tail), tail);
        buf_.size(tail);
        buf_offset_ = filesize_ - tail;
    } else {
        buf_.clear();
        buf_offset_ = filesize_;
    }

    return Status::ok();
}

Status PosixWritableFile::sync_dir_if_manifest() {
    Status status;
    if (!is_manifest_) { return status; }

    int fd = ::open(dirname_.c_str(), O_RDONLY | kOpenBaseFlags);
    if (fd < 0) {
        status = posix_error(dirname_, errno);
    } else {
        status = sync_fd(fd, dirname_);
        ::close(fd);
    }
    return status;
}

Status PosixWritableFile::sync_fd(int fd, const std::string &fd_path) {
    bool sync_success = ::fdatasync(fd) == 0;

    if (sync_success) { return Status::ok(); }
    return posix_error(fd_path, errno);
}

} // namespace ANCHORDB_NAMESPACE
