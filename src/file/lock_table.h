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

// In-process duplicate-lock tracking shared by every platform's Env.
//
// An OS lock is owned by the file handle, so two lock_file() calls for the same
// path inside one process can both succeed.  The table rejects the second one
// before the OS lock is attempted.  Nothing here touches an OS lock, a handle,
// or a file descriptor -- the OS half lives in file/posix/lock_table.h
// (fcntl F_SETLK) and file/win/lock_table.h (LockFileEx).

#include "anchordb/anchordb_namespace.h"
#include <mutex>
#include <set>
#include <string>

namespace ANCHORDB_NAMESPACE {

// In-process set of locked files. Prevents double-locking. Thread-safe.
class LockTable {
  public:
    // Returns true if `fname` was not already locked and is now recorded.
    bool insert(const std::string &fname) {
        std::lock_guard<std::mutex> lock(mu_);
        return locked_files_.insert(fname).second;
    }

    void remove(const std::string &fname) {
        std::lock_guard<std::mutex> lock(mu_);
        locked_files_.erase(fname);
    }

  private:
    std::mutex mu_;
    std::set<std::string> locked_files_;
};

} // namespace ANCHORDB_NAMESPACE
