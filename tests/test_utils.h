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
#include "util/utility.h"
#include <cache/util.h>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <new>
#include <string>
#include <string_view>

namespace adb = ANCHORDB_NAMESPACE;

// Interns every key into a process-lifetime pool so the string_view stays valid
// even when callers pass a temporary like "k" + std::to_string(i). A deque never
// relocates existing elements, keeping earlier views valid.
inline adb::KeyHash make_key(std::string_view key, uint64_t hash) {
    static std::deque<std::string> pool;
    pool.emplace_back(key);
    return {pool.back(), hash};
}

// A heap-allocated cache value that reports its own lifetime.  Every cache policy
// stores an opaque void* and frees it by invoking the supplied CacheDeleter, so
// counting live instances tells a test exactly which entries were reclaimed and
// when.  `live_count` is a reference to the test's counter.
struct TrackedValue {
    size_t *live_count;
    int id;

    TrackedValue(size_t *live, int value_id) : live_count(live), id(value_id) { ++*live; }

    // Plain function-pointer deleter compatible with CacheDeleter.
    static void deleter(std::string_view /*key*/, void *raw) {
        auto *v = static_cast<TrackedValue *>(raw);
        if (v->live_count != nullptr) { --*v->live_count; }
        delete v;
    }
};
