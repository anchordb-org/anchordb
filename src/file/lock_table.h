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
