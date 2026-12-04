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

#include <cache/sharded_cache.h>

#include "anchordb/cache.h"
#include "anchordb/options.h"
#include "cache/arc.h"
#include "cache/clockpro.h"
#include "cache/lirs.h"
#include "cache/lru.h"
#include "cache/util.h"
#include "test_utils.h"
#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <memory>
#include <string>
#include <string_view>

namespace {

// Ties each replacement policy to the entry type it stores so a single typed
// fixture can drive ShardedCache<Shard, Entry> for every policy.
template <typename Shard> struct ShardEntry;

template <> struct ShardEntry<adb::LRUCache> {
    using type = adb::LRUHandle;
};
template <> struct ShardEntry<adb::ARCCache> {
    using type = adb::ARCHandle;
};
template <> struct ShardEntry<adb::LIRSCache> {
    using type = adb::LIRSHandle;
};
template <> struct ShardEntry<adb::ClockProCache> {
    using type = adb::ClockProHandle;
};

using ShardTypes = testing::Types<adb::LRUCache, adb::ARCCache, adb::LIRSCache, adb::ClockProCache>;

// Values are heap TrackedValues bound to the fixture's `live_` counter; the
// cache frees them through TrackedValue::deleter, so `live_` tracks resident
// entries exactly.  ShardedCache takes ownership of the shards but not the
// cache, so every test builds its own through make_cache().
template <typename Shard> struct ShardedCacheTest : testing::Test {
    using Entry = typename ShardEntry<Shard>::type;
    using Cache = adb::ShardedCache<Shard, Entry>;

    // Build a cache whose total capacity is `capacity` bytes across all shards.
    std::unique_ptr<Cache> make_cache(size_t capacity) {
        return std::make_unique<Cache>(capacity, adb::MapType::Swiss);
    }

    void *new_value(uint64_t tag) { return new TrackedValue(&live_, static_cast<int>(tag)); }

    // Inserts and immediately resets the handle, leaving the entry evictable.
    void put(adb::Cache &cache, const std::string &key, int charge = 10) {
        adb::Cache::Handle h = cache.insert(make_key(key, 0).key, new_value(0), charge, TrackedValue::deleter);
        ASSERT_TRUE(h);
    }

    bool contains(adb::Cache &cache, const std::string &key) {
        adb::Cache::Handle h = cache.lookup(make_key(key, 0).key);
        return static_cast<bool>(h);
    }

    size_t live_ = 0;
};

TYPED_TEST_SUITE(ShardedCacheTest, ShardTypes);

} // namespace

TYPED_TEST(ShardedCacheTest, StartsEmpty) {
    auto cache = this->make_cache(1024);
    EXPECT_EQ(cache->total_charge(), 0u);
    EXPECT_FALSE(this->contains(*cache, "a"));
}

TYPED_TEST(ShardedCacheTest, InsertAndLookup) {
    auto cache = this->make_cache(1024);
    void *inserted = nullptr;

    {
        adb::Cache::Handle h = cache->insert(make_key("a", 0).key, this->new_value(1), 10, TrackedValue::deleter);
        ASSERT_TRUE(h);
        inserted = h.value();
        EXPECT_NE(inserted, nullptr);
    }

    EXPECT_EQ(cache->total_charge(), 10u);

    adb::Cache::Handle h = cache->lookup(make_key("a", 0).key);
    ASSERT_TRUE(h);
    // The stored value survives the insert handle's scope.
    EXPECT_EQ(h.value(), inserted);
    EXPECT_EQ(this->live_, 1u);
}

TYPED_TEST(ShardedCacheTest, EraseFreesValue) {
    auto cache = this->make_cache(1024);
    this->put(*cache, "a");

    cache->erase(make_key("a", 0).key);

    EXPECT_EQ(this->live_, 0u);
    EXPECT_FALSE(this->contains(*cache, "a"));
    EXPECT_EQ(cache->total_charge(), 0u);
}

TYPED_TEST(ShardedCacheTest, EraseMissingKeyIsNoOp) {
    auto cache = this->make_cache(1024);
    cache->erase(make_key("missing", 0).key);
    EXPECT_EQ(cache->total_charge(), 0u);
}

TYPED_TEST(ShardedCacheTest, ReinsertReplacesExistingValue) {
    auto cache = this->make_cache(1024);
    this->put(*cache, "a");
    this->put(*cache, "a");

    EXPECT_EQ(this->live_, 1u);
    EXPECT_EQ(cache->total_charge(), 10u);
}

TYPED_TEST(ShardedCacheTest, LookupMissReturnsEmptyHandle) {
    auto cache = this->make_cache(1024);
    this->put(*cache, "a");
    EXPECT_FALSE(this->contains(*cache, "other"));
}

TYPED_TEST(ShardedCacheTest, KeysSpreadAcrossShards) {
    // Sharding picks the shard from the top hash bits, so many distinct keys
    // must all stay reachable through the facade.
    auto cache = this->make_cache(64 * 1024);
    constexpr int kKeys = 256;
    for (int i = 0; i < kKeys; ++i) { this->put(*cache, "key-" + std::to_string(i)); }

    EXPECT_EQ(this->live_, static_cast<size_t>(kKeys));
    for (int i = 0; i < kKeys; ++i) { EXPECT_TRUE(this->contains(*cache, "key-" + std::to_string(i))); }
}

TYPED_TEST(ShardedCacheTest, HandleKeepsValueAliveWhilePinned) {
    auto cache = this->make_cache(1024);

    adb::Cache::Handle pinned = cache->insert(make_key("a", 0).key, this->new_value(1), 10, TrackedValue::deleter);
    ASSERT_TRUE(pinned);
    EXPECT_EQ(this->live_, 1u);

    cache->erase(make_key("a", 0).key);
    // No longer in the cache, but the pinned value is still alive.
    EXPECT_FALSE(this->contains(*cache, "a"));
    EXPECT_EQ(this->live_, 1u);

    pinned.reset();
    EXPECT_EQ(this->live_, 0u);
}

TYPED_TEST(ShardedCacheTest, PruneDropsUnpinnedEntries) {
    auto cache = this->make_cache(1024);
    this->put(*cache, "a");
    this->put(*cache, "b");
    this->put(*cache, "c");

    cache->prune();

    EXPECT_EQ(this->live_, 0u);
    EXPECT_EQ(cache->total_charge(), 0u);
    EXPECT_FALSE(this->contains(*cache, "a"));
}

TYPED_TEST(ShardedCacheTest, NewIdIsUniquePerCache) {
    auto cache = this->make_cache(1024);
    uint64_t first = cache->new_id();
    uint64_t second = cache->new_id();

    EXPECT_NE(first, second);
    EXPECT_GT(first, 0u);
}

TYPED_TEST(ShardedCacheTest, ZeroCapacityStoresNothing) {
    auto cache = this->make_cache(0);

    adb::Cache::Handle h = cache->insert(make_key("a", 0).key, this->new_value(1), 10, TrackedValue::deleter);
    ASSERT_TRUE(h);
    EXPECT_FALSE(cache->lookup(make_key("a", 0).key));
    EXPECT_EQ(cache->total_charge(), 0u);

    h.reset();
    EXPECT_EQ(this->live_, 0u);
}

TYPED_TEST(ShardedCacheTest, DistinguishesByInexactHashInputs) {
    // Distinct keys that might collide at the hash level must still map back to
    // their own value through the shard index.
    auto cache = this->make_cache(1024);
    this->put(*cache, "alpha");
    this->put(*cache, "beta");

    adb::Cache::Handle a = cache->lookup(make_key("alpha", 0).key);
    adb::Cache::Handle b = cache->lookup(make_key("beta", 0).key);
    ASSERT_TRUE(a);
    ASSERT_TRUE(b);
    EXPECT_NE(a.value(), b.value());
}
