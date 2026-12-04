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

// POSIX advisory file locking for file/lock_table.h.
//
// F_SETLK takes an exclusive write lock on the whole file.  It is the
// non-blocking form: if another process holds the lock, fcntl reports EAGAIN
// and lock_or_unlock returns -1, so a second opener fails fast instead of
// hanging.  The lock is released implicitly when the fd closes, but Env still
// unlocks explicitly so a failed unlock is visible to the caller.

#include "anchordb/anchordb_namespace.h"
#include "anchordb/env.h"
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <utility>

namespace ANCHORDB_NAMESPACE {

// Acquires or releases an exclusive lock on |fd|.  Returns 0 on success and -1
// on failure, leaving errno set.
inline int lock_or_unlock(int fd, bool lock) {
    errno = 0;
    struct ::flock file_lock_info;
    std::memset(&file_lock_info, 0, sizeof(file_lock_info));
    file_lock_info.l_type = (lock ? F_WRLCK : F_UNLCK);
    file_lock_info.l_whence = SEEK_SET;
    file_lock_info.l_start = 0;
    file_lock_info.l_len = 0;
    return ::fcntl(fd, F_SETLK, &file_lock_info);
}

// A held POSIX advisory lock: the fd it was taken on and the locked file name.
// `filename` lets unlock_file() drop the matching LockTable entry.
class PosixFileLock : public FileLock {
  public:
    PosixFileLock(int fd, std::string filename) : fd_(fd), filename_(std::move(filename)) {}

    PosixFileLock(const PosixFileLock &) = delete;
    PosixFileLock &operator=(const PosixFileLock &) = delete;

    int fd() const { return fd_; }
    const std::string &filename() const { return filename_; }

  private:
    const int fd_;
    const std::string filename_;
};

} // namespace ANCHORDB_NAMESPACE
