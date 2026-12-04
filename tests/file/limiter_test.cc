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

#include "file/limiter.h"
#include "test_utils.h"
#include <atomic>
#include <gtest/gtest.h>
#include <thread>
#include <type_traits>

namespace {

// Limiter stands in for a budget of open file descriptors, so it must never be
// copied or assigned: a copy would hand out a second independent budget.
static_assert(!std::is_copy_constructible_v<adb::Limiter>);
static_assert(!std::is_copy_assignable_v<adb::Limiter>);
static_assert(!std::is_move_assignable_v<adb::Limiter>);

struct LimiterTest : testing::Test {
    // Fills every slot and returns how many it managed to take.
    static int fill(adb::Limiter &limiter, int capacity) {
        int taken = 0;
        while (taken < capacity && limiter.acquire()) { ++taken; }
        return taken;
    }
};

} // namespace

TEST_F(LimiterTest, StartsWithCapacityFree) {
    adb::Limiter limiter(3);
    EXPECT_EQ(3, fill(limiter, 3));
    EXPECT_FALSE(limiter.acquire());
}

TEST_F(LimiterTest, ReleaseReturnsASlot) {
    adb::Limiter limiter(1);
    ASSERT_TRUE(limiter.acquire());
    EXPECT_FALSE(limiter.acquire());

    limiter.release();

    EXPECT_TRUE(limiter.acquire());
    EXPECT_FALSE(limiter.acquire());
}

// A refused acquire must not consume a slot, otherwise repeated failed attempts
// would drain the budget and it would never recover.
TEST_F(LimiterTest, RefusedAcquireDoesNotConsumeSlot) {
    adb::Limiter limiter(2);
    ASSERT_EQ(2, fill(limiter, 2));

    for (int i = 0; i < 100; ++i) { EXPECT_FALSE(limiter.acquire()); }

    limiter.release();
    EXPECT_TRUE(limiter.acquire());
}

TEST_F(LimiterTest, ZeroCapacityNeverAcquires) {
    adb::Limiter limiter(0);
    EXPECT_FALSE(limiter.acquire());

    // A stray release opens exactly one slot.
    limiter.release();
    EXPECT_TRUE(limiter.acquire());
    EXPECT_FALSE(limiter.acquire());
}

// Concurrent acquirer/releaser pairs must not exceed the budget, and every slot
// must be free again once all threads finish.
TEST_F(LimiterTest, ConcurrentAccessNeverExceedsCapacity) {
    constexpr int kCapacity = 4;
    constexpr int kThreads = 8;
    constexpr int kIterations = 2000;
    adb::Limiter limiter(kCapacity);

    std::atomic<int> in_use{0};
    std::atomic<int> peak{0};
    std::atomic<int> acquired{0};

    std::thread threads[kThreads];
    for (auto &t : threads) {
        t = std::thread([&]() {
            for (int i = 0; i < kIterations; ++i) {
                if (!limiter.acquire()) { continue; }
                const int now = in_use.fetch_add(1) + 1;
                int seen = peak.load();
                while (now > seen && !peak.compare_exchange_weak(seen, now)) {}
                acquired.fetch_add(1);
                in_use.fetch_sub(1);
                limiter.release();
            }
        });
    }
    for (auto &t : threads) { t.join(); }

    EXPECT_GT(acquired.load(), 0);
    EXPECT_LE(peak.load(), kCapacity);
    EXPECT_EQ(kCapacity, fill(limiter, kCapacity));
}
