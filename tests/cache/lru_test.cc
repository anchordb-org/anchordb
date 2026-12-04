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

#include "cache/util.h"
#include "test_utils.h"
#include <cache/lru.h>
#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <string>

namespace {

// Shared helpers driven by each test's own cache.  A value is a heap
// TrackedValue bound to the fixture's `live_` counter; the cache frees it by
// calling TrackedValue::deleter, so `live_` tracks resident entries exactly.
struct LruCacheTest : testing::Test {
    // Default capacity gives room for four 10-byte entries.
    adb::LRUCache cache_{40};
    size_t live_ = 0;

    void *new_value(uint64_t tag) { return new TrackedValue(&live_, static_cast<int>(tag)); }

    // Inserts and immediately releases, leaving the entry evictable.
    void put(adb::LRUCache &cache, const std::string &key, uint64_t hash, int charge = 10) {
        adb::LRUHandle *h = cache.insert(make_key(key, hash).key, hash, new_value(hash), charge, TrackedValue::deleter);
        ASSERT_NE(h, nullptr);
        cache.release(h);
    }

    void put(const std::string &key, uint64_t hash, int charge = 10) { put(cache_, key, hash, charge); }

    bool contains(adb::LRUCache &cache, const std::string &key, uint64_t hash) {
        adb::LRUHandle *h = cache.lookup(make_key(key, hash).key, hash);
        if (h == nullptr) { return false; }
        cache.release(h);
        return true;
    }

    bool contains(const std::string &key, uint64_t hash) { return contains(cache_, key, hash); }
};

} // namespace

TEST_F(LruCacheTest, StartsEmpty) {
    EXPECT_EQ(cache_.total_charge(), 0u);
    EXPECT_FALSE(contains("a", 1));
}

TEST_F(LruCacheTest, InsertAndLookup) {
    put("a", 1);

    adb::LRUHandle *h = cache_.lookup(make_key("a", 1).key, 1);
    ASSERT_NE(h, nullptr);
    EXPECT_EQ(h->charge, 10u);
    cache_.release(h);
    EXPECT_EQ(live_, 1u);
}

TEST_F(LruCacheTest, EraseFreesValue) {
    put("a", 1);
    EXPECT_EQ(live_, 1u);

    cache_.erase(make_key("a", 1).key, 1);

    EXPECT_EQ(live_, 0u);
    EXPECT_FALSE(contains("a", 1));
    EXPECT_EQ(cache_.total_charge(), 0u);
}

TEST_F(LruCacheTest, EraseMissingKeyIsNoOp) {
    cache_.erase(make_key("missing", 99).key, 99);
    EXPECT_EQ(cache_.total_charge(), 0u);
}

TEST_F(LruCacheTest, ReinsertReplacesExistingValue) {
    put("a", 1);
    put("a", 1);

    // The previous value must have been reclaimed by the replacement.
    EXPECT_EQ(live_, 1u);
    EXPECT_EQ(cache_.total_charge(), 10u);
}

TEST_F(LruCacheTest, LookupMissReturnsNull) { EXPECT_EQ(cache_.lookup(make_key("other", 2).key, 2), nullptr); }

TEST_F(LruCacheTest, PruneDropsUnreferencedEntries) {
    put("a", 1);
    put("b", 2);

    cache_.prune();

    EXPECT_EQ(live_, 0u);
    EXPECT_EQ(cache_.total_charge(), 0u);
    EXPECT_FALSE(contains("a", 1));
}

TEST_F(LruCacheTest, PruneKeepsPinnedEntries) {
    adb::LRUHandle *pinned = cache_.insert(make_key("a", 1).key, 1, new_value(1), 10, TrackedValue::deleter);
    ASSERT_NE(pinned, nullptr);

    cache_.prune();

    // Pinned while a handle is outstanding, so it survives prune.
    EXPECT_EQ(cache_.total_charge(), 10u);
    EXPECT_EQ(live_, 1u);
    cache_.release(pinned);
    EXPECT_EQ(live_, 1u);
    EXPECT_EQ(cache_.total_charge(), 10u);
}

TEST_F(LruCacheTest, EvictsLeastRecentlyUsed) {
    put("a", 1);
    put("b", 2);
    put("c", 3);
    put("d", 4); // exactly at capacity

    // Touch "a" so "b" becomes least-recently-used.
    EXPECT_TRUE(contains("a", 1));

    put("e", 5); // now over capacity -> evict "b"
    EXPECT_FALSE(contains("b", 2));
    EXPECT_TRUE(contains("a", 1));
    EXPECT_TRUE(contains("c", 3));
    EXPECT_TRUE(contains("d", 4));
    EXPECT_TRUE(contains("e", 5));
    EXPECT_EQ(live_, 4u);
}

TEST_F(LruCacheTest, SetCapacityAllowsEviction) {
    put("a", 1);
    put("b", 2);

    cache_.set_capacity(10);
    put("c", 3); // over capacity, evicts the LRU entry

    EXPECT_LE(cache_.total_charge(), 10u);
}

TEST_F(LruCacheTest, ZeroCapacityStoresNothing) {
    adb::LRUCache cache(0);
    adb::LRUHandle *h = cache.insert(make_key("a", 1).key, 1, new_value(1), 10, TrackedValue::deleter);
    ASSERT_NE(h, nullptr);

    EXPECT_EQ(h->refs, 1u);
    EXPECT_EQ(cache.lookup(make_key("a", 1).key, 1), nullptr);
    EXPECT_EQ(cache.total_charge(), 0u);

    // Releasing the sole handle frees the value.
    cache.release(h);
    EXPECT_EQ(live_, 0u);
}
