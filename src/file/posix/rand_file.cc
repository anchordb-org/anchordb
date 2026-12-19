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
#include "memory/aligned_buffer.h"
#include "port/port.h" // IWYU pragma: keep
#include <cstddef>
#include <cstring>
#include <fcntl.h>
#include <string_view>
#include <unistd.h>

namespace ANCHORDB_NAMESPACE {

Status PosixRandFile::read(uint64_t offset, size_t n, std::string_view *result, char *scratch) {
    *result = std::string_view();

    if (n == 0) { return Status::ok(); }
    if (scratch == nullptr) { return Status::invalid_argument("PosixRandFile: null scratch"); }

    const size_t want = n;
    const bool needs_alignment = direct_io_ && (!is_aligned(reinterpret_cast<uintptr_t>(scratch)) ||
                                                !is_aligned(static_cast<uintptr_t>(offset)) || !is_aligned(want));
    if (!needs_alignment) {
        size_t got = 0;
        Status s = detail::pread(filename_, fd_, scratch, want, offset, &got);
        if (!s.is_ok()) { return s; }
        *result = std::string_view(scratch, got);
        return Status::ok();
    }

    // Round the request out to whole blocks; it may run past EOF, which just gives a short read.
    const uint64_t read_offset = align_down(offset);
    const size_t skip = static_cast<size_t>(offset - read_offset);
    const uint64_t aligned_end = align_up(static_cast<uint64_t>(offset + want));
    const size_t read_size = static_cast<size_t>(aligned_end - read_offset);

    size_t io_align = io_alignment_ != 0 ? io_alignment_ : kDirectIoAlignment;
    AlignedBuffer bounce(read_size, io_align);
    if (!bounce.is_allocated()) { return Status::io_error("PosixRandFile: cannot allocate aligned buffer", filename_); }

    size_t got = 0;
    Status s = detail::pread(filename_, fd_, reinterpret_cast<char *>(bounce.data()), read_size, read_offset, &got);
    if (!s.is_ok()) { return s; }

    const size_t payload = got > skip ? std::min(got - skip, want) : 0;
    if (payload > 0) { std::memcpy(scratch, bounce.data() + skip, payload); }
    *result = std::string_view(scratch, payload);
    return Status::ok();
}

} // namespace ANCHORDB_NAMESPACE
