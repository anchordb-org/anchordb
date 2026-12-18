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
#include "anchordb/options.h"
#include "cache/util.h"
#include "util/list.h"
#include "util/map/map_dispatch.h"
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string_view>

namespace ANCHORDB_NAMESPACE {

class ARCCache {
  public:
    explicit ARCCache(size_t capacity = 0, MapType t = MapType::Swiss)
        : capacity_(capacity), usage_(0), p_(0), entries_(capacity, t) {}

    ~ARCCache() { prune(); }

    ARCCache(const ARCCache &) = delete;
    ARCCache &operator=(const ARCCache &) = delete;

    ARCCache(ARCCache &&other) noexcept : capacity_(other.capacity_) {
        std::lock_guard<std::mutex> lock_other(other.mutex_);
        usage_ = other.usage_;
        p_ = other.p_;
        t1_lru_ = std::move(other.t1_lru_);
        t1_in_use_ = std::move(other.t1_in_use_);
        t2_lru_ = std::move(other.t2_lru_);
        t2_in_use_ = std::move(other.t2_in_use_);
        b1_ = std::move(other.b1_);
        b2_ = std::move(other.b2_);
        entries_ = std::move(other.entries_);
    }

    ARCCache &operator=(ARCCache &&other) noexcept {
        if (this != &other) {
            std::lock_guard<std::mutex> lock_this(this->mutex_);
            std::lock_guard<std::mutex> lock_other(other.mutex_);

            capacity_ = other.capacity_;
            usage_ = other.usage_;
            p_ = other.p_;
            t1_lru_ = std::move(other.t1_lru_);
            t1_in_use_ = std::move(other.t1_in_use_);
            t2_lru_ = std::move(other.t2_lru_);
            t2_in_use_ = std::move(other.t2_in_use_);
            b1_ = std::move(other.b1_);
            b2_ = std::move(other.b2_);
            entries_ = std::move(other.entries_);
        }
        return *this;
    }

    void set_capacity(size_t capacity) { capacity_ = capacity; }

    ArcHandle *insert(std::string_view key, uint64_t hash, void *value, size_t charge, CacheDeleter deleter);
    ArcHandle *get(std::string_view key, uint64_t hash);
    void release(ArcHandle *handle);
    void erase(std::string_view key, uint64_t hash);
    void prune();
    size_t total_charge() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return usage_;
    }

  private:
    bool finish_erase(ArcHandle *e);
    void ref(ArcHandle *e);
    void unref(ArcHandle *e);
    void replace(const HashedKey &key, bool in_b2);
    void remove_ghost_(ArcHandle *e);

    size_t capacity_;
    mutable std::mutex mutex_;
    size_t usage_;
    size_t p_; // Target size for T1

    // Recent entries
    List<ArcHandle *> t1_lru_;
    List<ArcHandle *> t1_in_use_;

    // Frequent entries
    List<ArcHandle *> t2_lru_;
    List<ArcHandle *> t2_in_use_;

    // Ghost entries (metadata only, value evicted)
    List<ArcHandle *> b1_;
    List<ArcHandle *> b2_;

    MapDispatch<ArcHandle *> entries_;
};

} // namespace ANCHORDB_NAMESPACE
