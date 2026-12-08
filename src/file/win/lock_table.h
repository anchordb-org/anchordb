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
#include <string>
#include <utility>
#include <windows.h>

namespace ANCHORDB_NAMESPACE {

// Locks or unlocks the whole file. Returns 0, or -1 with GetLastError() set.
inline int lock_or_unlock(HANDLE handle, bool lock) {
    OVERLAPPED overlapped{};
    if (lock) {
        BOOL ok = ::LockFileEx(handle, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, MAXDWORD, MAXDWORD,
                               &overlapped);
        return ok ? 0 : -1;
    }

    BOOL ok = ::UnlockFileEx(handle, 0, MAXDWORD, MAXDWORD, &overlapped);
    return ok ? 0 : -1;
}

// The HANDLE and filename of a held lock; unlock_file() uses the filename
// to drop the matching LockTable entry.
class WindowsFileLock : public FileLock {
  public:
    WindowsFileLock(HANDLE handle, std::string filename) : handle_(handle), filename_(std::move(filename)) {}

    WindowsFileLock(const WindowsFileLock &) = delete;
    WindowsFileLock &operator=(const WindowsFileLock &) = delete;

    HANDLE handle() const { return handle_; }
    const std::string &filename() const { return filename_; }

  private:
    const HANDLE handle_;
    const std::string filename_;
};

} // namespace ANCHORDB_NAMESPACE
