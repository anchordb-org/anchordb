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
#include <cerrno> // IWYU pragma: keep
#include <cstddef>
#include <cstdint>
#include <cstring>

#if defined(_WIN32)
    #include <windows.h>
#endif

namespace ANCHORDB_NAMESPACE {

constexpr const size_t kWritableFileBufferSize = 65536; // 64KB
constexpr const size_t kSeqFileBufferSize = 4194304;    // 4MB
constexpr const size_t kDirectIoAlignment = 4096;

constexpr uintptr_t kAlignMask = static_cast<uintptr_t>(kDirectIoAlignment) - 1;

inline constexpr bool is_aligned(uintptr_t x) { return (x & kAlignMask) == 0; }
inline constexpr uint64_t align_down(uint64_t x) { return x & ~static_cast<uint64_t>(kAlignMask); }
inline constexpr uint64_t align_up(uint64_t x) { return (x + kAlignMask) & ~static_cast<uint64_t>(kAlignMask); }

constexpr unsigned kMaxReapBatch = 256;
constexpr const char *kBatchContext = "<batch>";
constexpr size_t kMaxBounceRetention = 4;

#if !defined(_WIN32)
inline Status posix_error(const std::string &context, int errnum) {
    if (errnum == ENOENT) {
        return Status::not_found(context, std::strerror(errnum));
    } else {
        return Status::io_error(context, std::strerror(errnum));
    }
}
#else
inline std::string format_win32_message(DWORD error_code) {
    char *msg_buf = nullptr;
    DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS;

    DWORD len = ::FormatMessageA(flags, nullptr, error_code, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                                 reinterpret_cast<LPSTR>(&msg_buf), 0, nullptr);

    if (len == 0 || msg_buf == nullptr) { return "Win32 error " + std::to_string(error_code); }

    std::string message(msg_buf, len);
    ::LocalFree(msg_buf);

    // Trim trailing carriage return and newline characters added by FormatMessage.
    while (!message.empty() && (message.back() == '\r' || message.back() == '\n')) { message.pop_back(); }
    return message;
}

inline Status win_error(const std::string &context, DWORD error_code) {
    std::string message = format_win32_message(error_code);
    if (error_code == ERROR_FILE_NOT_FOUND || error_code == ERROR_PATH_NOT_FOUND) {
        return Status::not_found(context, message);
    }
    return Status::io_error(context, message);
}
#endif

} // namespace ANCHORDB_NAMESPACE
