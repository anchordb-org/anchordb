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

#include "rand_file.h"
#include "anchordb/anchordb_namespace.h"
#include "file/util.h"
#include "io.h"
#include "port/port.h" // IWYU pragma: keep
#include "util/aligned_buffer.h"
#include <cstddef>
#include <cstring>
#include <fcntl.h>
#include <string_view>
#include <unistd.h>

namespace ANCHORDB_NAMESPACE {

namespace {

// Closes a transient fd on scope exit; an unowned fd is left alone.
struct FdCloser {
    int fd;
    bool owned;
    ~FdCloser() {
        if (owned && fd >= 0) { ::close(fd); }
    }
};

} // namespace

Status PosixRandFile::open_transient_fd_(int *fd) const {
    int flags = O_RDONLY | kOpenBaseFlags;
    if (direct_io_) { flags |= O_DIRECT; }

    const int opened = ::open(filename_.c_str(), flags, 0644);
    if (opened < 0) { return posix_error(filename_, errno); }
    *fd = opened;
    return Status::ok();
}

Status PosixRandFile::read(uint64_t offset, size_t n, std::string_view *result, char *scratch) {
    *result = std::string_view();

    int target_fd = fd_;
    if (!has_permanent_fd_) {
        Status s = open_transient_fd_(&target_fd);
        if (!s.is_ok()) { return s; }
    }
    const FdCloser closer{target_fd, !has_permanent_fd_};

    if (n == 0) { return Status::ok(); }
    if (scratch == nullptr) { return Status::invalid_argument("read: null scratch"); }

    const size_t want = n;

    const bool needs_alignment = direct_io_ && (!is_aligned(reinterpret_cast<uintptr_t>(scratch)) ||
                                                !is_aligned(static_cast<uintptr_t>(offset)) || !is_aligned(want));
    if (!needs_alignment) {
        size_t got = 0;
        Status s = detail::pread(filename_, target_fd, scratch, want, offset, &got);
        if (!s.is_ok()) { return s; }
        *result = std::string_view(scratch, got);
        return Status::ok();
    }

    // Round the request out to whole blocks; it may run past EOF, which just
    // gives a short read.
    const uint64_t read_offset = align_down(offset);
    const size_t skip = static_cast<size_t>(offset - read_offset);
    const uint64_t aligned_end = align_up(static_cast<uint64_t>(offset + want));
    const size_t read_size = static_cast<size_t>(aligned_end - read_offset);

    size_t io_align = io_alignment_ != 0 ? io_alignment_ : kDirectIoAlignment;
    AlignedBuffer bounce(read_size, io_align);
    if (!bounce.is_allocated()) { return Status::io_error("read: cannot allocate aligned buffer", filename_); }

    size_t got = 0;
    Status s = detail::pread(filename_, target_fd, bounce.data(), read_size, read_offset, &got);
    if (!s.is_ok()) { return s; }

    // Copy out only the requested window; the bounce buffer dies here.
    const size_t payload = got > skip ? std::min(got - skip, want) : 0;
    if (payload > 0) { std::memcpy(scratch, bounce.data() + skip, payload); }
    *result = std::string_view(scratch, payload);
    return Status::ok();
}

} // namespace ANCHORDB_NAMESPACE
