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
#include "file/limiter.h"
#include "file/util.h"
#include <cstddef>
#include <string>
#include <windows.h>

namespace ANCHORDB_NAMESPACE {

namespace {

inline bool is_valid_win_handle(HANDLE h) { return h != nullptr && h != INVALID_HANDLE_VALUE; }

// Closes a transient HANDLE on scope exit; an unowned HANDLE is left alone.
struct HandleCloser {
    HANDLE handle;
    bool owned;
    ~HandleCloser() {
        if (owned && is_valid_win_handle(handle)) { ::CloseHandle(handle); }
    }
};

} // namespace

// Random-access reader. With a valid HANDLE it owns that handle and releases
// the limiter slot on destruction; otherwise it opens the file per read.
class WindowsRandFile final : public RandFile {
  public:
    WindowsRandFile(std::string filename, HANDLE handle, Limiter *limiter, Env *env, bool direct_io = true,
                    size_t io_alignment = kDirectIoAlignment)
        : filename_(std::move(filename)), has_permanent_handle_(is_valid_win_handle(handle)),
          handle_(has_permanent_handle_ ? handle : nullptr), limiter_(limiter), env_(env), direct_io_(direct_io),
          io_alignment_(io_alignment) {}

    ~WindowsRandFile() override {
        if (has_permanent_handle_) {
            ::CloseHandle(handle_);
            if (limiter_ != nullptr) { limiter_->release(); }
        }
    }

    FileHandle handle() override { return FileHandle::from_ptr(handle_); }

    // Reads up to `n` bytes at `offset` into `scratch`. Thread-safe on one reader.
    Status read(uint64_t offset, size_t n, std::string_view *result, char *scratch) override;

  private:
    // Opens a one-shot HANDLE when there is no permanent one.
    Status open_transient_handle_(HANDLE *out_handle) const;

    const std::string filename_;
    const bool has_permanent_handle_;
    const HANDLE handle_;
    Limiter *const limiter_;
    Env *const env_;
    const bool direct_io_;
    const size_t io_alignment_;
};

} // namespace ANCHORDB_NAMESPACE
