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

// REFERENCE ONLY -- not compiled.
//
// The Env and file layers are still being stabilised, so every Windows
// implementation under src/env/ and src/file/win/ is commented out until that
// architecture settles.  This sketch is kept as a reference for the Win32
// counterpart of file/posix/lock_table.h; it is intentionally not listed as a
// source in CMakeLists.txt.
//
// Mapping to the POSIX calls in file/posix/lock_table.h, one for one:
//   F_WRLCK  -> LockFileEx(LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY)
//   F_UNLCK  -> UnlockFileEx
//   SEEK_SET, start 0, len 0 (to EOF) -> whole-file range 0..MAXDWORD
// The _IMMEDIATELY flag keeps the call non-blocking, matching F_SETLK, so a
// second opener gets an error instead of spinning.
//
// Note that LockFileEx locks a byte range, not the handle, and the lock is held
// until UnlockFileEx is called with an equivalent OVERLAPPED.

// #include "anchordb/anchordb_namespace.h"
// #include "anchordb/env.h"
// #include <cstdint>
// #include <string>
// #include <utility>

// #ifndef WIN32_LEAN_AND_MEAN
//     #define WIN32_LEAN_AND_MEAN
// #endif
// #include <windows.h>

// namespace ANCHORDB_NAMESPACE {

// // Acquires or releases an exclusive lock on |hFile|.  Returns 0 on success and
// // -1 on failure, mirroring fcntl(2).
// inline int lock_or_unlock(HANDLE hFile, bool lock) {
//     OVERLAPPED overlapped = {}; // Zeroed offset and event: lock starts at byte 0.
//     const DWORD lock_low = 0;
//     const DWORD lock_high = MAXDWORD; // Whole file, however large it grows.

//     const BOOL ok = lock ? LockFileEx(hFile, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, lock_low,
//                                       lock_high, &overlapped)
//                          : UnlockFileEx(hFile, 0, lock_low, lock_high, &overlapped);
//     return ok ? 0 : -1;
// }

// // A held Win32 lock: the handle it was taken on and the locked file name.
// class WinFileLock : public FileLock {
//   public:
//     WinFileLock(HANDLE hFile, std::string filename) : hFile_(hFile), filename_(std::move(filename)) {}

//     WinFileLock(const WinFileLock &) = delete;
//     WinFileLock &operator=(const WinFileLock &) = delete;

//     HANDLE hFile() const { return hFile_; }
//     const std::string &filename() const { return filename_; }

//   private:
//     const HANDLE hFile_;
//     const std::string filename_;
// };

// } // namespace ANCHORDB_NAMESPACE
