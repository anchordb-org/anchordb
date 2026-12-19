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
#include "file/util.h"
#include "memory/aligned_buffer.h"
#include "port/port.h" // IWYU pragma: keep
#include <cstddef>
#include <unistd.h>

namespace ANCHORDB_NAMESPACE {

// Sequential reader over fd. Uses *buf when given; otherwise allocates one only
// in direct-I/O mode.
class PosixSeqFile final : public SeqFile {
  public:
    PosixSeqFile(std::string filename, int fd, AlignedBuffer *buf = nullptr, bool direct_io = false)
        : fd_(fd), filename_(std::move(filename)), offset_(0), direct_io_(direct_io), buf_file_offset_(0),
          buf_bytes_valid_(0) {
        if (buf != nullptr) {
            buf_ = std::move(*buf);
        } else if (direct_io_) {
            buf_ = AlignedBuffer(kSeqFileBufferSize, kDirectIoAlignment);
        }
    }

    ~PosixSeqFile() override {
        if (fd_ >= 0) { ::close(fd_); }
    }

    Status read(size_t n, std::string_view *result, char *scratch) override;
    Status skip(uint64_t n) override;

  private:
    // Fills buf_ with the block-aligned window containing offset_.
    Status refill_buffer_();

    // Buffered-path hints; the O_DIRECT path bypasses the page cache.
    void advise_sequential_();
    void prefetch_();

    const int fd_;
    const std::string filename_;
    uint64_t offset_;
    const bool direct_io_;

    AlignedBuffer buf_;
    uint64_t buf_file_offset_;
    size_t buf_bytes_valid_;
    bool advised_ = false;
};

} // namespace ANCHORDB_NAMESPACE
