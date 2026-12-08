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
#include "file/limiter.h"
#include "file/util.h"
#include <cstddef>
#include <cstdint>
#include <unistd.h>

namespace ANCHORDB_NAMESPACE {

// Random-access reader. With fd >= 0 it owns that fd and releases the limiter
// slot on destruction; otherwise it opens the file per read.
class PosixRandFile final : public RandFile {
  public:
    PosixRandFile(std::string filename, int fd, Limiter *limiter, bool direct_io = false,
                  size_t io_alignment = kDirectIoAlignment)
        : filename_(std::move(filename)), has_permanent_fd_(fd >= 0), fd_(fd), limiter_(limiter), direct_io_(direct_io),
          io_alignment_(io_alignment) {}

    ~PosixRandFile() override {
        if (has_permanent_fd_) {
            ::close(fd_);
            if (limiter_ != nullptr) { limiter_->release(); }
        }
    }

    FileHandle handle() override { return FileHandle::from_fd(fd_); }

    // Reads up to `n` bytes at `offset` into `scratch`. Thread-safe on one reader.
    Status read(uint64_t offset, size_t n, std::string_view *result, char *scratch) override;

  private:
    // Opens a one-shot fd when there is no permanent one.
    Status open_transient_fd_(int *fd) const;

    const std::string filename_;
    const bool has_permanent_fd_;
    const int fd_;
    Limiter *const limiter_;
    const bool direct_io_;
    const size_t io_alignment_;
};

} // namespace ANCHORDB_NAMESPACE
