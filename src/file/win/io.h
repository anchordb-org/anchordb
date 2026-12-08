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
#include "anchordb/status.h"
#include "file/util.h"
#include "windows.h" // IWYU pragma: keep
#include <cstddef>
#include <limits>
#include <stdlib.h>

namespace ANCHORDB_NAMESPACE {

namespace detail {

// Reads up to |n| bytes from the current file offset.
inline Status read(const std::string &filename, HANDLE handle, char *dst, size_t n, size_t *bytes_read) {
    *bytes_read = 0;
    constexpr DWORD kMaxChunk = std::numeric_limits<DWORD>::max();

    while (*bytes_read < n) {
        size_t remaining = n - *bytes_read;
        DWORD to_read = static_cast<DWORD>(remaining < kMaxChunk ? remaining : kMaxChunk);
        DWORD chunk_read = 0;

        if (!::ReadFile(handle, dst + *bytes_read, to_read, &chunk_read, nullptr)) {
            return win_error(filename, ::GetLastError());
        }
        if (chunk_read == 0) { break; }
        *bytes_read += static_cast<size_t>(chunk_read);
    }
    return Status::ok();
}

// Reads up to |n| bytes at an absolute |offset|.
inline Status pread(const std::string &filename, HANDLE handle, char *dst, size_t n, uint64_t offset,
                    size_t *bytes_read) {
    *bytes_read = 0;
    constexpr DWORD kMaxChunk = std::numeric_limits<DWORD>::max();

    while (*bytes_read < n) {
        uint64_t current_offset = offset + static_cast<uint64_t>(*bytes_read);
        size_t remaining = n - *bytes_read;
        DWORD to_read = static_cast<DWORD>(remaining < kMaxChunk ? remaining : kMaxChunk);
        DWORD chunk_read = 0;

        OVERLAPPED overlapped{};
        overlapped.Offset = static_cast<DWORD>(current_offset & 0xFFFFFFFFULL);
        overlapped.OffsetHigh = static_cast<DWORD>((current_offset >> 32) & 0xFFFFFFFFULL);

        BOOL ok = ::ReadFile(handle, dst + *bytes_read, to_read, &chunk_read, &overlapped);
        if (!ok) {
            DWORD err = ::GetLastError();
            if (err == ERROR_HANDLE_EOF) { break; }
            return win_error(filename, err);
        }
        if (chunk_read == 0) { break; }
        *bytes_read += static_cast<size_t>(chunk_read);
    }
    return Status::ok();
}

// Writes all |n| bytes at an absolute |offset|.
inline Status pwrite(const std::string &filename, HANDLE handle, const char *src, size_t n, uint64_t offset) {
    size_t written = 0;
    constexpr DWORD kMaxChunk = std::numeric_limits<DWORD>::max();

    while (written < n) {
        uint64_t current_offset = offset + static_cast<uint64_t>(written);
        size_t remaining = n - written;
        DWORD to_write = static_cast<DWORD>(remaining < kMaxChunk ? remaining : kMaxChunk);
        DWORD chunk_written = 0;

        OVERLAPPED overlapped{};
        overlapped.Offset = static_cast<DWORD>(current_offset & 0xFFFFFFFFULL);
        overlapped.OffsetHigh = static_cast<DWORD>((current_offset >> 32) & 0xFFFFFFFFULL);

        if (!::WriteFile(handle, src + written, to_write, &chunk_written, &overlapped)) {
            return win_error(filename, ::GetLastError());
        }
        if (chunk_written == 0) { return win_error(filename, ERROR_DISK_FULL); }
        written += static_cast<size_t>(chunk_written);
    }
    return Status::ok();
}

} // namespace detail

} // namespace ANCHORDB_NAMESPACE
