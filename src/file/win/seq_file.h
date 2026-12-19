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
#include <string>
#include <windows.h>

namespace ANCHORDB_NAMESPACE {

// Sequential reader over handle. Uses *buf when given; otherwise allocates one
// only in direct-I/O mode.
class WindowsSeqFile final : public SeqFile {
  public:
    WindowsSeqFile(std::string filename, HANDLE handle, AlignedBuffer *buf = nullptr, bool direct_io = false)
        : handle_(handle), filename_(std::move(filename)), offset_(0), direct_io_(direct_io), buf_file_offset_(0),
          buf_bytes_valid_(0) {
        if (buf != nullptr) {
            buf_ = std::move(*buf);
        } else if (direct_io_) {
            buf_ = AlignedBuffer(kSeqFileBufferSize, kDirectIoAlignment);
        }
    }

    ~WindowsSeqFile() override {
        if (handle_ != INVALID_HANDLE_VALUE && handle_ != nullptr) { ::CloseHandle(handle_); }
    }

    Status read(size_t n, std::string_view *result, char *scratch) override;
    Status skip(uint64_t n) override;

  private:
    // Fills buf_ with the block-aligned window containing offset_.
    Status refill_buffer_();

    const HANDLE handle_;
    const std::string filename_;
    uint64_t offset_;
    const bool direct_io_;

    AlignedBuffer buf_;
    uint64_t buf_file_offset_;
    size_t buf_bytes_valid_;
};

} // namespace ANCHORDB_NAMESPACE
