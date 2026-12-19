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
#include <cstddef>
#include <string>
#include <windows.h>

namespace ANCHORDB_NAMESPACE {

class WindowsRandFile final : public RandFile {
  public:
    WindowsRandFile(std::string filename, HANDLE handle, Env *env, bool direct_io = true,
                    size_t io_alignment = kDirectIoAlignment)
        : filename_(std::move(filename)), handle_(handle), env_(env), direct_io_(direct_io),
          io_alignment_(io_alignment) {}

    ~WindowsRandFile() override { ::CloseHandle(handle_); }

    FileHandle handle() override { return FileHandle::from_ptr(handle_); }

    // Reads up to `n` bytes at `offset` into `scratch`. Thread-safe on one reader.
    Status read(uint64_t offset, size_t n, std::string_view *result, char *scratch) override;

  private:
    const std::string filename_;
    const HANDLE handle_;
    Env *const env_;
    const bool direct_io_;
    const size_t io_alignment_;
};

} // namespace ANCHORDB_NAMESPACE
