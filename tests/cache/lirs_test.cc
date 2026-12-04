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
#include <cache/lirs.h>
#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <string>

namespace {

// See lru_test.cc for the fixture shape: values are heap TrackedValues bound to
// `live_`, and the cache frees them via TrackedValue::deleter.
struct LirsCacheTest : testing::Test {
    // Capacity for four 10-byte entries (LIR gets 95%, HIR the rest).
    adb::LIRSCache cache_{40};
    size_t live_ = 0;

    void *new_value(uint64_t tag) { return new TrackedValue(&live_, static_cast<int>(tag)); }

    void put(adb::LIRSCache &cache, const std::string &key, uint64_t hash, int charge = 10) {
        adb::LIRSHandle *h =
            cache.insert(make_key(key, hash).key, hash, new_value(hash), charge, TrackedValue::deleter);
        ASSERT_NE(h, nullptr);
        cache.release(h);
    }

    void put(const std::string &key, uint64_t hash, int charge = 10) { put(cache_, key, hash, charge); }

    bool contains(adb::LIRSCache &cache, const std::string &key, uint64_t hash) {
        adb::LIRSHandle *h = cache.lookup(make_key(key, hash).key, hash);
        if (h == nullptr) { return false; }
        cache.release(h);
        return true;
    }

    bool contains(const std::string &key, uint64_t hash) { return contains(cache_, key, hash); }
};

} // namespace

TEST_F(LirsCacheTest, StartsEmpty) {
    EXPECT_EQ(cache_.total_charge(), 0u);
    EXPECT_FALSE(contains("a", 1));
}

TEST_F(LirsCacheTest, InsertAndLookup) {
    put("a", 1);

    adb::LIRSHandle *h = cache_.lookup(make_key("a", 1).key, 1);
    ASSERT_NE(h, nullptr);
    EXPECT_EQ(h->charge, 10u);
    cache_.release(h);
    EXPECT_EQ(live_, 1u);
}

TEST_F(LirsCacheTest, EraseFreesValue) {
    put("a", 1);

    cache_.erase(make_key("a", 1).key, 1);

    EXPECT_EQ(live_, 0u);
    EXPECT_FALSE(contains("a", 1));
    EXPECT_EQ(cache_.total_charge(), 0u);
}

TEST_F(LirsCacheTest, EraseMissingKeyIsNoOp) {
    cache_.erase(make_key("missing", 99).key, 99);
    EXPECT_EQ(cache_.total_charge(), 0u);
}

TEST_F(LirsCacheTest, ReinsertReplacesExistingValue) {
    put("a", 1);
    put("a", 1);

    EXPECT_EQ(live_, 1u);
    EXPECT_EQ(cache_.total_charge(), 10u);
}

TEST_F(LirsCacheTest, LookupMissReturnsNull) { EXPECT_EQ(cache_.lookup(make_key("other", 2).key, 2), nullptr); }

TEST_F(LirsCacheTest, EvictsWhenOverCapacity) {
    put("a", 1);
    put("b", 2);
    put("c", 3);
    put("d", 4);

    put("e", 5); // over capacity -> HIR entry is evicted

    EXPECT_LE(cache_.total_charge(), 40u);
}

TEST_F(LirsCacheTest, ReusedKeyStaysResident) {
    // A key touched repeatedly should behave as LIR and remain resident.
    put("hot", 100);
    for (int i = 0; i < 5; ++i) { EXPECT_TRUE(contains("hot", 100)); }

    for (int i = 0; i < 6; ++i) { put("churn" + std::to_string(i), 1000 + static_cast<uint64_t>(i)); }

    EXPECT_TRUE(contains("hot", 100));
    EXPECT_LE(cache_.total_charge(), 40u);
}

TEST_F(LirsCacheTest, PruneDropsUnreferencedEntries) {
    put("a", 1);
    put("b", 2);

    cache_.prune();

    EXPECT_EQ(cache_.total_charge(), 0u);
    EXPECT_FALSE(contains("a", 1));
}

TEST_F(LirsCacheTest, PruneKeepsPinnedEntries) {
    adb::LIRSHandle *pinned = cache_.insert(make_key("a", 1).key, 1, new_value(1), 10, TrackedValue::deleter);
    ASSERT_NE(pinned, nullptr);

    cache_.prune();

    EXPECT_EQ(cache_.total_charge(), 10u);
    EXPECT_EQ(live_, 1u);
    cache_.release(pinned);
    EXPECT_EQ(live_, 1u);
}

TEST_F(LirsCacheTest, ZeroCapacityUsesHistoryOnly) {
    // LIRS still keeps a non-resident history node at capacity 0, but a fresh
    // insert must not leave a resident value behind.
    adb::LIRSCache cache(0);
    adb::LIRSHandle *h = cache.insert(make_key("a", 1).key, 1, new_value(1), 10, TrackedValue::deleter);
    ASSERT_NE(h, nullptr);
    cache.release(h);

    EXPECT_EQ(cache.total_charge(), 0u);
}
