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
#include <bit>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace ANCHORDB_NAMESPACE {

template <typename T> class LinearMap {
  public:
    explicit LinearMap(size_t initial_capacity = 16) : capacity_(round_upto_power_of_two_(initial_capacity)), size_(0) {
        buckets_.reserve(capacity_);
    }

    bool contains(KeyHash hkey) const;
    T get(KeyHash hkey) const;
    void insert(KeyHash hkey, T value);
    T remove(KeyHash hkey);

    void clear() {
        size_ = 0;
        buckets_.clear();
    }

    size_t size() const { return size_; }
    size_t capacity() const { return capacity_; }

  private:
    struct Bucket {
        KeyHash hashed_key;
        T value;
        bool occupied{false};
    };
    static constexpr double kMaxLoadFactor = 0.65;

    std::vector<Bucket> buckets_;
    size_t capacity_;
    size_t size_;

    size_t mask_(uint64_t hash) const { return static_cast<size_t>(hash & (capacity_ - 1)); }
    size_t next_index_(size_t current_idx) const { return (current_idx + 1) & (capacity_ - 1); }
    static size_t round_upto_power_of_two_(size_t val) { return std::bit_ceil(val); }
    void shift_back_(size_t delete_idx);
    void resize_(size_t new_capacity);
};

template <typename T> bool LinearMap<T>::contains(KeyHash hkey) const {
    if (size_ == 0) return false;

    size_t idx = mask_(hkey.hash);
    while (buckets_[idx].occupied) {
        if (buckets_[idx].hashed_key.hash == hkey.hash && buckets_[idx].hashed_key.key == hkey.key) { return true; }
        idx = next_index_(idx);
    }

    return false;
}

template <typename T> T LinearMap<T>::get(KeyHash hkey) const {
    if (size_ == 0) { return T(); }

    size_t idx = mask_(hkey.hash);
    while (buckets_[idx].occupied) {
        if (buckets_[idx].hashed_key.hash == hkey.hash && buckets_[idx].hashed_key.key == hkey.key) {
            return buckets_[idx].value;
        }
        idx = next_index_(idx);
    }

    return T();
}

template <typename T> void LinearMap<T>::insert(KeyHash hkey, T value) {
    if (size_ + 1 > static_cast<size_t>(capacity_ * kMaxLoadFactor)) { resize_(capacity_ * 2); }

    size_t idx = mask_(hkey.hash);
    while (buckets_[idx].occupied) {
        if (buckets_[idx].hashed_key.hash == hkey.hash && buckets_[idx].hashed_key.key == hkey.key) {
            buckets_[idx].value = value;
            return;
        }
        idx = next_index_(idx);
    }

    buckets_[idx] = Bucket{hkey, value, true};
    size_++;
}

template <typename T> T LinearMap<T>::remove(KeyHash hkey) {
    if (size_ == 0) return T();

    size_t idx = mask_(hkey.hash);
    T result;
    while (buckets_[idx].occupied) {
        if (buckets_[idx].hashed_key.hash == hkey.hash && buckets_[idx].hashed_key.key == hkey.key) {
            result = buckets_[idx].value;
            shift_back_(idx);
            size_--;
            return result;
        }
        idx = next_index_(idx);
    }

    return T();
}

template <typename T> void LinearMap<T>::shift_back_(size_t delete_idx) {
    size_t curr = delete_idx;
    size_t next = next_index_(curr);

    while (buckets_[next].occupied) {
        size_t home_bucket = mask_(buckets_[next].hashed_key.hash);
        if ((curr < next && (home_bucket <= curr || home_bucket > next)) ||
            (curr > next && (home_bucket <= curr && home_bucket > next))) {
            buckets_[curr] = buckets_[next];
            curr = next;
        }
        next = next_index_(next);
    }

    buckets_[curr] = Bucket{};
}

template <typename T> void LinearMap<T>::resize_(size_t new_capacity) {
    std::vector<Bucket> old_buckets = std::move(buckets_);
    capacity_ = new_capacity;
    size_ = 0;
    buckets_ = std::vector<Bucket>(capacity_);

    for (const auto &bucket : old_buckets) {
        if (bucket.occupied) {
            size_t idx = mask_(bucket.hashed_key.hash);
            while (buckets_[idx].occupied) { idx = next_index_(idx); }
            buckets_[idx] = bucket;
            size_++;
        }
    }
}

} // namespace ANCHORDB_NAMESPACE
