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

#include <cache/detail/linear_map.h>

#include "test_utils.h"
#include <cstddef>
#include <gtest/gtest.h>
#include <string>
#include <string_view>

namespace {

struct LinearMapTest : testing::Test {
    explicit LinearMapTest(size_t capacity = 16) : map_(capacity) {}

    adb::LinearMap<std::string> map_;
};

} // namespace

TEST_F(LinearMapTest, StartsEmpty) {
    EXPECT_EQ(map_.size(), 0u);
    EXPECT_GE(map_.capacity(), 16u);
    EXPECT_FALSE(map_.contains(make_key("a", 1)));
    EXPECT_EQ(map_.get(make_key("a", 1)), std::string{});
}

TEST_F(LinearMapTest, InsertAndGet) {
    map_.insert(make_key("a", 1), "alpha");
    map_.insert(make_key("b", 2), "beta");

    EXPECT_EQ(map_.size(), 2u);
    EXPECT_TRUE(map_.contains(make_key("a", 1)));
    EXPECT_TRUE(map_.contains(make_key("b", 2)));
    EXPECT_EQ(map_.get(make_key("a", 1)), "alpha");
    EXPECT_EQ(map_.get(make_key("b", 2)), "beta");
}

TEST_F(LinearMapTest, InsertExistingKeyOverwritesValue) {
    map_.insert(make_key("a", 1), "first");
    map_.insert(make_key("a", 1), "second");

    EXPECT_EQ(map_.size(), 1u);
    EXPECT_EQ(map_.get(make_key("a", 1)), "second");
}

TEST_F(LinearMapTest, DifferentHashOfSameKeyIsDistinct) {
    // Lookups match on both the hash and the key bytes, not the key alone.
    map_.insert(make_key("a", 1), "one");
    EXPECT_FALSE(map_.contains(make_key("a", 2)));
    EXPECT_EQ(map_.get(make_key("a", 2)), std::string{});
}

TEST_F(LinearMapTest, EqualHashesButDifferentKeysCollide) {
    // Forced probe collisions must still keep distinct keys apart.
    map_.insert(make_key("a", 1), "alpha");
    map_.insert(make_key("b", 1), "beta");
    map_.insert(make_key("c", 1), "gamma");

    EXPECT_EQ(map_.size(), 3u);
    EXPECT_EQ(map_.get(make_key("a", 1)), "alpha");
    EXPECT_EQ(map_.get(make_key("b", 1)), "beta");
    EXPECT_EQ(map_.get(make_key("c", 1)), "gamma");
}

TEST_F(LinearMapTest, RemoveReturnsValueAndKeyDisappears) {
    map_.insert(make_key("a", 1), "alpha");
    map_.insert(make_key("b", 2), "beta");

    EXPECT_EQ(map_.remove(make_key("a", 1)), "alpha");
    EXPECT_EQ(map_.size(), 1u);
    EXPECT_FALSE(map_.contains(make_key("a", 1)));
    EXPECT_TRUE(map_.contains(make_key("b", 2)));
}

TEST_F(LinearMapTest, RemoveMissingKeyReturnsDefault) {
    map_.insert(make_key("a", 1), "alpha");
    EXPECT_EQ(map_.remove(make_key("missing", 99)), std::string{});
    EXPECT_EQ(map_.size(), 1u);
}

TEST_F(LinearMapTest, RemoveEmptyMapReturnsDefault) { EXPECT_EQ(map_.remove(make_key("a", 1)), std::string{}); }

TEST_F(LinearMapTest, BackwardShiftKeepsCollisionChainReachable) {
    // With every key hashing to the same bucket, removing the first entry
    // must still leave the later ones findable (no tombstones).
    map_.insert(make_key("a", 7), "alpha");
    map_.insert(make_key("b", 7), "beta");
    map_.insert(make_key("c", 7), "gamma");

    map_.remove(make_key("a", 7));

    EXPECT_TRUE(map_.contains(make_key("b", 7)));
    EXPECT_TRUE(map_.contains(make_key("c", 7)));
    EXPECT_EQ(map_.get(make_key("b", 7)), "beta");
    EXPECT_EQ(map_.get(make_key("c", 7)), "gamma");
}

TEST_F(LinearMapTest, ReinsertAfterRemove) {
    map_.insert(make_key("a", 1), "first");
    map_.remove(make_key("a", 1));
    map_.insert(make_key("a", 1), "second");

    EXPECT_EQ(map_.size(), 1u);
    EXPECT_EQ(map_.get(make_key("a", 1)), "second");
}

TEST_F(LinearMapTest, ClearEmptiesMap) {
    map_.insert(make_key("a", 1), "alpha");
    map_.insert(make_key("b", 2), "beta");

    map_.clear();

    EXPECT_EQ(map_.size(), 0u);
    EXPECT_FALSE(map_.contains(make_key("a", 1)));
}

TEST_F(LinearMapTest, GrowsBeyondInitialCapacity) {
    for (int i = 0; i < 100; ++i) { map_.insert(make_key("k" + std::to_string(i), i), "v" + std::to_string(i)); }

    EXPECT_EQ(map_.size(), 100u);
    EXPECT_GT(map_.capacity(), 100u);

    for (int i = 0; i < 100; ++i) {
        EXPECT_EQ(map_.get(make_key("k" + std::to_string(i), i)), "v" + std::to_string(i));
    }
}

TEST_F(LinearMapTest, RoundUpsCapacityToPowerOfTwo) {
    adb::LinearMap<int> odd(3);
    EXPECT_EQ(odd.capacity(), 4u);
}
