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

class LRUCache {
  public:
    explicit LRUCache(size_t capacity = 0, MapType t = MapType::Swiss)
        : capacity_(capacity), usage_(0), map_(capacity, t) {}
    ~LRUCache() { prune(); }

    LRUCache(const LRUCache &) = delete;
    LRUCache &operator=(const LRUCache &) = delete;

    LRUCache(LRUCache &&other) noexcept : capacity_(other.capacity_) {
        other.mutex_.lock();
        usage_ = other.usage_;
        lru_ = std::move(other.lru_);
        in_use_ = std::move(other.in_use_);
        map_ = std::move(other.map_);
        other.mutex_.unlock();
    }

    LRUCache &operator=(LRUCache &&other) noexcept {
        if (this != &other) {
            this->mutex_.lock();
            other.mutex_.lock();

            capacity_ = other.capacity_;
            usage_ = other.usage_;
            lru_ = std::move(other.lru_);
            in_use_ = std::move(other.in_use_);
            map_ = std::move(other.map_);

            this->mutex_.unlock();
            other.mutex_.unlock();
        }
        return *this;
    }

    void set_capacity(size_t capacity) { capacity_ = capacity; }

    LruHandle *insert(std::string_view key, uint64_t hash, void *value, size_t charge, CacheDeleter deleter);
    LruHandle *get(std::string_view key, uint64_t hash);
    void release(LruHandle *handle);
    void erase(std::string_view key, uint64_t hash);
    void prune();
    size_t total_charge() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return usage_;
    }

  private:
    bool finish_erase(LruHandle *e);
    void ref(LruHandle *e);
    void unref(LruHandle *e);

    size_t capacity_;
    mutable std::mutex mutex_;
    size_t usage_;

    List<LruHandle *> lru_;
    List<LruHandle *> in_use_;
    MapDispatch<LruHandle *> map_;
};

} // namespace ANCHORDB_NAMESPACE
