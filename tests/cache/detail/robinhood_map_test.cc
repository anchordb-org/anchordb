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

#include <cache/detail/robinhood_map.h>

#include "test_utils.h"
#include <cstddef>
#include <gtest/gtest.h>
#include <string>
#include <string_view>

namespace {

struct RobinHoodMapTest : testing::Test {
    explicit RobinHoodMapTest(size_t capacity = 16) : map_(capacity) {}

    adb::RobinHoodMap<std::string> map_;
};

} // namespace

TEST_F(RobinHoodMapTest, StartsEmpty) {
    EXPECT_EQ(map_.size(), 0u);
    EXPECT_GE(map_.capacity(), 16u);
    EXPECT_FALSE(map_.contains(make_key("a", 1)));
    EXPECT_EQ(map_.get(make_key("a", 1)), std::string{});
}

TEST_F(RobinHoodMapTest, InsertAndGet) {
    map_.insert(make_key("a", 1), "alpha");
    map_.insert(make_key("b", 2), "beta");

    EXPECT_EQ(map_.size(), 2u);
    EXPECT_TRUE(map_.contains(make_key("a", 1)));
    EXPECT_EQ(map_.get(make_key("a", 1)), "alpha");
    EXPECT_EQ(map_.get(make_key("b", 2)), "beta");
}

TEST_F(RobinHoodMapTest, InsertExistingKeyOverwritesValue) {
    map_.insert(make_key("a", 1), "first");
    map_.insert(make_key("a", 1), "second");

    EXPECT_EQ(map_.size(), 1u);
    EXPECT_EQ(map_.get(make_key("a", 1)), "second");
}

TEST_F(RobinHoodMapTest, DifferentHashOfSameKeyIsDistinct) {
    map_.insert(make_key("a", 1), "one");
    EXPECT_FALSE(map_.contains(make_key("a", 2)));
}

TEST_F(RobinHoodMapTest, HeavyCollisionsStillResolve) {
    // All keys share a bucket, forcing Robin Hood displacement.
    for (int i = 0; i < 10; ++i) { map_.insert(make_key("k" + std::to_string(i), 42), "v" + std::to_string(i)); }

    for (int i = 0; i < 10; ++i) {
        EXPECT_EQ(map_.get(make_key("k" + std::to_string(i), 42)), "v" + std::to_string(i));
    }
}

TEST_F(RobinHoodMapTest, RemoveReturnsValueAndKeyDisappears) {
    map_.insert(make_key("a", 1), "alpha");
    map_.insert(make_key("b", 2), "beta");

    EXPECT_EQ(map_.remove(make_key("a", 1)), "alpha");
    EXPECT_EQ(map_.size(), 1u);
    EXPECT_FALSE(map_.contains(make_key("a", 1)));
    EXPECT_TRUE(map_.contains(make_key("b", 2)));
}

TEST_F(RobinHoodMapTest, RemoveMissingKeyReturnsDefault) {
    map_.insert(make_key("a", 1), "alpha");
    EXPECT_EQ(map_.remove(make_key("missing", 99)), std::string{});
    EXPECT_EQ(map_.size(), 1u);
}

TEST_F(RobinHoodMapTest, RemoveEmptyMapReturnsDefault) { EXPECT_EQ(map_.remove(make_key("a", 1)), std::string{}); }

TEST_F(RobinHoodMapTest, BackwardShiftKeepsDisplacedEntriesFindable) {
    map_.insert(make_key("a", 9), "alpha");
    map_.insert(make_key("b", 9), "beta");
    map_.insert(make_key("c", 9), "gamma");

    map_.remove(make_key("a", 9));

    EXPECT_TRUE(map_.contains(make_key("b", 9)));
    EXPECT_TRUE(map_.contains(make_key("c", 9)));
    EXPECT_EQ(map_.get(make_key("b", 9)), "beta");
    EXPECT_EQ(map_.get(make_key("c", 9)), "gamma");
}

TEST_F(RobinHoodMapTest, ReinsertAfterRemove) {
    map_.insert(make_key("a", 1), "first");
    map_.remove(make_key("a", 1));
    map_.insert(make_key("a", 1), "second");

    EXPECT_EQ(map_.size(), 1u);
    EXPECT_EQ(map_.get(make_key("a", 1)), "second");
}

TEST_F(RobinHoodMapTest, ClearEmptiesMap) {
    map_.insert(make_key("a", 1), "alpha");
    map_.clear();

    EXPECT_EQ(map_.size(), 0u);
    EXPECT_FALSE(map_.contains(make_key("a", 1)));
}

TEST_F(RobinHoodMapTest, GrowsBeyondInitialCapacity) {
    for (int i = 0; i < 100; ++i) { map_.insert(make_key("k" + std::to_string(i), i), "v" + std::to_string(i)); }

    EXPECT_EQ(map_.size(), 100u);
    EXPECT_GT(map_.capacity(), 100u);

    for (int i = 0; i < 100; ++i) {
        EXPECT_EQ(map_.get(make_key("k" + std::to_string(i), i)), "v" + std::to_string(i));
    }
}
