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
#include "file/filename.h"
#include "file/util.h"
#include "memory/aligned_buffer.h"
#include <cstdint>
#include <string>
#include <windows.h>

namespace ANCHORDB_NAMESPACE {

namespace {

inline Status truncate_handle(HANDLE handle, const std::string &filename, uint64_t size) {
    LARGE_INTEGER target;
    target.QuadPart = static_cast<LONGLONG>(size);
    if (!::SetFilePointerEx(handle, target, nullptr, FILE_BEGIN)) { return win_error(filename, ::GetLastError()); }
    if (!::SetEndOfFile(handle)) { return win_error(filename, ::GetLastError()); }
    return Status::ok();
}

} // namespace

// Buffered sequential writer. In direct/unbuffered I/O mode, writes are
// sector-padded and trimmed back to the logical size.
class WindowsWritableFile final : public WritableFile {
  public:
    WindowsWritableFile(std::string filename, HANDLE handle, AlignedBuffer *buf = nullptr, bool direct_io = true,
                        uint64_t initial_filesize = 0)
        : filename_(std::move(filename)), is_manifest_(is_manifest(filename_)), dirname_(dirname(filename_)),
          handle_(handle), filesize_(initial_filesize), direct_io_(direct_io), buf_offset_(initial_filesize) {
        if (buf != nullptr) {
            buf_ = std::move(*buf);
        } else {
            buf_ = AlignedBuffer(kWritableFileBufferSize, kDirectIoAlignment);
        }
    }

    ~WindowsWritableFile() override {
        if (handle_ != INVALID_HANDLE_VALUE && handle_ != nullptr) { close(); }
    }

    Status append(std::string_view data) override;
    Status flush() override { return flush_buffer(); }
    Status close() override;
    Status sync() override;

  private:
    Status write_at_(const char *src, size_t len, uint64_t offset);
    Status flush_buffer();
    Status sync_dir_if_manifest();
    Status sync_handle(HANDLE handle, const std::string &path, bool allow_dir_access_denied = false);

    bool is_manifest(const std::string &filename) {
        uint64_t number = 0;
        FileType type;
        return parse_filename(filename, &number, &type) && type == FileType::kDescriptorFile;
    }

    const std::string filename_;
    const bool is_manifest_;
    const std::string dirname_;
    HANDLE handle_;
    uint64_t filesize_;
    const bool direct_io_;
    uint64_t buf_offset_;
    AlignedBuffer buf_;
};

} // namespace ANCHORDB_NAMESPACE
