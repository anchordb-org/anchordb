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

#include "anchordb/export.h"
#include <cstddef>
#include <cstdint>
#include <string>

#include "anchordb/anchordb_namespace.h"

namespace ANCHORDB_NAMESPACE {

// Identifies the probabilistic filter algorithm used for SSTable key lookup.
enum class FilterType : uint8_t { None = 0x0, Bloom = 0x1, Cuckoo = 0x2, Ribbon = 0x3 };

struct ANCHORDB_EXPORT Filter {
    // Unique codec identity / version tag for on-disk validation
    uint8_t id = 0;

    const void *state = nullptr;

    // Builds a filter over the `n` keys in `keys`, appending the serialized filter to `*dst`.
    void (*create)(const void *state, const std::string_view *keys, size_t n, std::string *dst) = nullptr;

    // Returns true if `key` may be in the set the filter was built from, or false if it is definitely absent.
    bool (*key_may_match)(const void *state, std::string_view key, std::string_view filter) = nullptr;

    // frees the configuration `state` when it was heap-allocated.
    void (*destroy)(const void *state) = nullptr;
};

Filter ANCHORDB_EXPORT new_bloom_filter(size_t bits_per_key);
Filter ANCHORDB_EXPORT new_cuckoo_filter();
Filter ANCHORDB_EXPORT new_ribbon_filter(size_t bits_per_key);

// Returns the built-in filter for `type`, sized with a default bits-per-key.
// Equivalent to calling the matching new_*_filter factory directly.
Filter ANCHORDB_EXPORT new_filter(FilterType type);

} // namespace ANCHORDB_NAMESPACE
