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

#include <cache/detail/swiss_map.h>

#include "test_utils.h"
#include <cstddef>
#include <gtest/gtest.h>
#include <string>
#include <string_view>

namespace {

struct SwissMapTest : testing::Test {
    explicit SwissMapTest(size_t capacity = 16) : map_(capacity) {}

    adb::SwissMap<std::string> map_;
};

} // namespace

TEST_F(SwissMapTest, StartsEmpty) {
    EXPECT_EQ(map_.size(), 0u);
    EXPECT_GE(map_.capacity(), 16u);
    EXPECT_FALSE(map_.contains(make_key("a", 1)));
    EXPECT_EQ(map_.get(make_key("a", 1)), std::string{});
}

TEST_F(SwissMapTest, InsertAndGet) {
    map_.insert(make_key("a", 1), "alpha");
    map_.insert(make_key("b", 2), "beta");

    EXPECT_EQ(map_.size(), 2u);
    EXPECT_TRUE(map_.contains(make_key("a", 1)));
    EXPECT_EQ(map_.get(make_key("a", 1)), "alpha");
    EXPECT_EQ(map_.get(make_key("b", 2)), "beta");
}

TEST_F(SwissMapTest, InsertExistingKeyOverwritesValue) {
    map_.insert(make_key("a", 1), "first");
    map_.insert(make_key("a", 1), "second");

    EXPECT_EQ(map_.size(), 1u);
    EXPECT_EQ(map_.get(make_key("a", 1)), "second");
}

TEST_F(SwissMapTest, EqualFingerprintDifferentKeysAreDistinguished) {
    // Same hash means the same 7-bit h2 fingerprint: the map must fall back to
    // a full hash + key comparison.
    map_.insert(make_key("a", 5), "alpha");
    EXPECT_FALSE(map_.contains(make_key("b", 5)));

    map_.insert(make_key("b", 5), "beta");
    EXPECT_EQ(map_.get(make_key("a", 5)), "alpha");
    EXPECT_EQ(map_.get(make_key("b", 5)), "beta");
}

TEST_F(SwissMapTest, RemoveReturnsValueAndKeyDisappears) {
    map_.insert(make_key("a", 1), "alpha");
    map_.insert(make_key("b", 2), "beta");

    EXPECT_EQ(map_.remove(make_key("a", 1)), "alpha");
    EXPECT_EQ(map_.size(), 1u);
    EXPECT_FALSE(map_.contains(make_key("a", 1)));
    EXPECT_TRUE(map_.contains(make_key("b", 2)));
}

TEST_F(SwissMapTest, RemoveMissingKeyReturnsDefault) {
    map_.insert(make_key("a", 1), "alpha");
    EXPECT_EQ(map_.remove(make_key("missing", 99)), std::string{});
    EXPECT_EQ(map_.size(), 1u);
}

TEST_F(SwissMapTest, RemoveEmptyMapReturnsDefault) { EXPECT_EQ(map_.remove(make_key("a", 1)), std::string{}); }

TEST_F(SwissMapTest, ReinsertPastTombstone) {
    // After a delete the slot becomes a tombstone; a reinsert of the same key
    // must be found again, and other keys in the probe group stay reachable.
    map_.insert(make_key("a", 3), "first");
    map_.insert(make_key("b", 3), "beta");
    map_.remove(make_key("a", 3));
    map_.insert(make_key("a", 3), "second");

    EXPECT_EQ(map_.size(), 2u);
    EXPECT_EQ(map_.get(make_key("a", 3)), "second");
    EXPECT_EQ(map_.get(make_key("b", 3)), "beta");
}

TEST_F(SwissMapTest, ClearEmptiesMap) {
    map_.insert(make_key("a", 1), "alpha");
    map_.clear();

    EXPECT_EQ(map_.size(), 0u);
    EXPECT_FALSE(map_.contains(make_key("a", 1)));
}

TEST_F(SwissMapTest, ChurnAfterRemovalsRehashesTombstones) {
    // Repeated insert/remove cycles on many keys exercise the tombstone-purge
    // path in insert() (resize in place) without growing forever.
    for (int round = 0; round < 5; ++round) {
        for (int i = 0; i < 20; ++i) { map_.insert(make_key("k" + std::to_string(i), i), "v"); }
        for (int i = 0; i < 20; ++i) { map_.remove(make_key("k" + std::to_string(i), i)); }
    }

    EXPECT_EQ(map_.size(), 0u);
}

TEST_F(SwissMapTest, GrowsBeyondInitialCapacity) {
    for (int i = 0; i < 100; ++i) { map_.insert(make_key("k" + std::to_string(i), i), "v" + std::to_string(i)); }

    EXPECT_EQ(map_.size(), 100u);
    EXPECT_GT(map_.capacity(), 100u);

    for (int i = 0; i < 100; ++i) {
        EXPECT_EQ(map_.get(make_key("k" + std::to_string(i), i)), "v" + std::to_string(i));
    }
}
