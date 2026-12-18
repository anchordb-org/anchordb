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
#include "anchordb/options.h"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "anchordb/anchordb_namespace.h"

namespace ANCHORDB_NAMESPACE {

class ANCHORDB_EXPORT Cache {
  public:
    Cache() = default;

    Cache(const Cache &) = delete;
    Cache &operator=(const Cache &) = delete;

    virtual ~Cache();

    class Handle {
      public:
        Handle() = default;
        ~Handle();

        Handle(const Handle &) = delete;
        Handle &operator=(const Handle &) = delete;
        Handle(Handle &&other) noexcept;
        Handle &operator=(Handle &&other) noexcept;

        void *value() const { return entry_ != nullptr ? cache_->value_(entry_) : nullptr; }
        explicit operator bool() const { return entry_ != nullptr; }
        void release();

      private:
        friend class Cache;
        Handle(Cache *cache, void *entry) : cache_(cache), entry_(entry) {}
        Cache *cache_ = nullptr;
        void *entry_ = nullptr;
    };

    // Inserts key -> value, and returns a handle pinning the new entry.
    // An existing entry for `key` is replaced.
    virtual Handle insert(std::string_view key, void *value, size_t charge,
                          void (*deleter)(std::string_view key, void *value)) = 0;

    // Returns a handle pinning `key`, or an empty handle on a miss.
    virtual Handle get(std::string_view key) = 0;

    // Drops the mapping for `key`.  Any outstanding Handles keep the entry
    // alive until they're destroyed.
    virtual void erase(std::string_view key) = 0;

    // Returns a fresh id unique within this cache.  Clients sharing one cache
    // can reserve an id and prefix it to their keys to avoid collisions.
    uint64_t new_id() { return next_id_.fetch_add(1, std::memory_order_relaxed) + 1; }

    // Drops entries that aren't pinned by any handle.
    virtual void prune() = 0;

    // Total charge of all entries currently resident.
    virtual size_t total_charge() const = 0;

  protected:
    Handle make_handle(void *entry) { return Handle(this, entry); }

  private:
    virtual void release_(void *entry) = 0;
    virtual void *value_(void *entry) = 0;

    std::atomic<uint64_t> next_id_{0};
};

inline Cache::Handle::Handle(Handle &&other) noexcept : cache_(other.cache_), entry_(other.entry_) {
    other.cache_ = nullptr;
    other.entry_ = nullptr;
}

inline Cache::Handle &Cache::Handle::operator=(Handle &&other) noexcept {
    if (this != &other) {
        release();
        cache_ = other.cache_;
        entry_ = other.entry_;
        other.cache_ = nullptr;
        other.entry_ = nullptr;
    }
    return *this;
}

inline Cache::Handle::~Handle() { release(); }

inline void Cache::Handle::release() {
    if (entry_ != nullptr) { cache_->release_(entry_); }
    cache_ = nullptr;
    entry_ = nullptr;
}

ANCHORDB_EXPORT Cache *new_cache(CacheType type, size_t capacity, MapType mt);
ANCHORDB_EXPORT Cache *new_lru_cache(size_t capacity, MapType mt);
ANCHORDB_EXPORT Cache *new_lirs_cache(size_t capacity, MapType mt);
ANCHORDB_EXPORT Cache *new_clock_pro_cache(size_t capacity, MapType mt);
ANCHORDB_EXPORT Cache *new_arc_cache(size_t capacity, MapType mt);

} // namespace ANCHORDB_NAMESPACE
