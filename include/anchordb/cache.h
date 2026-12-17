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

// Abstract in-memory block cache.
//
// Maps keys to caller-owned values and charges each entry against a capacity
// limit (usually its approximate size in bytes).  The cache never touches or
// frees values itself; it calls the `deleter` you pass in.
//
// Lifetimes: insert()/lookup() hand back a Handle that pins the entry.  An
// entry can only be reclaimed once every Handle on it is gone, so don't touch
// `value` after the handle dies.
//
// Thread-safety: implementations lock internally and may be shared across
// threads, but a Handle is not thread-safe and belongs to the cache that made it.
//
// Get one from new_lru_cache(), new_lirs_cache(), new_clock_pro_cache() or new_arc_cache().
class ANCHORDB_EXPORT Cache {
  public:
    Cache() = default;

    Cache(const Cache &) = delete;
    Cache &operator=(const Cache &) = delete;

    virtual ~Cache();

    // Move-only handle that keeps one entry alive.  The entry stays resident
    // until the last Handle on it is destroyed; an empty handle means a miss or
    // a rejected insertion.
    class Handle {
      public:
        Handle() = default;
        Handle(Handle &&other) noexcept;
        Handle &operator=(Handle &&other) noexcept;
        ~Handle();

        Handle(const Handle &) = delete;
        Handle &operator=(const Handle &) = delete;

        // The pinned value, or nullptr when empty.
        void *value() const { return entry_ != nullptr ? cache_->value_(entry_) : nullptr; }
        explicit operator bool() const { return entry_ != nullptr; }

        // Unpins the entry.  Safe on an empty handle.
        void release();

      private:
        friend class Cache;
        Handle(Cache *cache, void *entry) : cache_(cache), entry_(entry) {}

        Cache *cache_ = nullptr;
        void *entry_ = nullptr;
    };

    // Inserts key -> value, charging `charge` against the capacity, and returns
    // a handle pinning the new entry.
    //
    // An existing entry for `key` is replaced.  `deleter` is called with the key
    // and value once the entry is evicted, erased or destroyed; it owns freeing
    // `value`.
    virtual Handle insert(std::string_view key, void *value, size_t charge,
                          void (*deleter)(std::string_view key, void *value)) = 0;

    // Returns a handle pinning `key`, or an empty handle on a miss.
    virtual Handle lookup(std::string_view key) = 0;

    // Drops the mapping for `key`.  Any outstanding Handles keep the entry
    // alive until they're destroyed.
    virtual void erase(std::string_view key) = 0;

    // Returns a fresh id unique within this cache.  Clients sharing one cache
    // can reserve an id and prefix it to their keys to avoid collisions.  Kept
    // here so every cache, including subclasses, shares one counter.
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

// Creates a cache with the policy chosen by `type`.  `capacity` bounds the sum
// of entry charges; `mt` picks the index hash-map backend.  Used by the table
// and vLog reader caches.
ANCHORDB_EXPORT Cache *new_cache(CacheType type, size_t capacity, MapType mt);

// LRU policy.  Same capacity/map args as new_cache(); see src/cache/lru.h.
ANCHORDB_EXPORT Cache *new_lru_cache(size_t capacity, MapType mt);
// LIRS policy, see src/cache/lirs.h.
ANCHORDB_EXPORT Cache *new_lirs_cache(size_t capacity, MapType mt);
// CLOCK-Pro policy, see src/cache/clock_pro.h.
ANCHORDB_EXPORT Cache *new_clock_pro_cache(size_t capacity, MapType mt);
// ARC policy, see src/cache/arc.h.
ANCHORDB_EXPORT Cache *new_arc_cache(size_t capacity, MapType mt);

} // namespace ANCHORDB_NAMESPACE
