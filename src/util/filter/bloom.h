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
#include "anchordb/filter.h"
#include "util/hash.h"
#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <string_view>

namespace ANCHORDB_NAMESPACE {

namespace {
inline uint32_t bloom_hash(std::string_view key) { return murmurhash2_32(key.data(), key.size(), 0xbc9f1d34); }
} // namespace

struct BloomFilterState {
    size_t bits_per_key;
    size_t k;
};

// Filter is copied by value all over the engine (Options, TableCache,
// TableBuilder, TableReader, ...), so a heap-owned `state` cannot be freed
// safely: no copy knows whether it is the last owner.  Built-in states are
// therefore interned for the process lifetime and freed by `states`' destructor
// at shutdown; the Filter carries no owning pointer and `destroy` stays null.
inline const BloomFilterState *intern_bloom_state(size_t bits_per_key, size_t k) {
    static std::mutex mutex;
    static std::map<size_t, BloomFilterState> states;
    const std::lock_guard<std::mutex> lock(mutex);
    return &states.try_emplace(bits_per_key, BloomFilterState{bits_per_key, k}).first->second;
}

inline const char *bloom_name(const void *state_ptr) { return "anchordb.BuiltinBloomFilter"; }
void bloom_create(const void *state_ptr, const std::string_view *keys, size_t n, std::string *dst);
bool bloom_match(const void *state_ptr, std::string_view key, std::string_view bloom_filter);

inline Filter make_bloom_filter(size_t bits_per_key) {
    size_t bits_per_key_ = (bits_per_key > 0) ? bits_per_key : 10;
    // k = bits_per_key * ln(2)  ≈  bits_per_key * 0.69
    size_t k_ = static_cast<size_t>(static_cast<double>(bits_per_key_) * 0.69);
    if (k_ < 1) k_ = 1;
    if (k_ > 30) k_ = 30;
    const BloomFilterState *state = intern_bloom_state(bits_per_key_, k_);

    return Filter{state, &bloom_name, &bloom_create, &bloom_match, nullptr};
}

} // namespace ANCHORDB_NAMESPACE
