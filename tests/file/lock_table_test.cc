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

#include "test_utils.h"
#include <atomic>
#include <file/lock_table.h>
#include <gtest/gtest.h>
#include <string>
#include <thread>

namespace {

// The table is the in-process half of lock_file(): it must reject a second lock
// on a name, accept unrelated names, and forget a name once removed.
struct LockTableTest : testing::Test {};

} // namespace

TEST_F(LockTableTest, StartsEmptyAndAcceptsFirstLock) {
    adb::LockTable table;
    EXPECT_TRUE(table.insert("db/LOCK"));
}

TEST_F(LockTableTest, SecondInsertOfSameNameFails) {
    adb::LockTable table;
    ASSERT_TRUE(table.insert("db/LOCK"));
    EXPECT_FALSE(table.insert("db/LOCK"));
}

TEST_F(LockTableTest, UnrelatedNamesAreIndependent) {
    adb::LockTable table;
    ASSERT_TRUE(table.insert("a/LOCK"));
    EXPECT_TRUE(table.insert("b/LOCK"));
    EXPECT_FALSE(table.insert("a/LOCK"));
    EXPECT_FALSE(table.insert("b/LOCK"));
}

TEST_F(LockTableTest, RemoveAllowsRelock) {
    adb::LockTable table;
    ASSERT_TRUE(table.insert("db/LOCK"));
    ASSERT_FALSE(table.insert("db/LOCK"));

    table.remove("db/LOCK");

    EXPECT_TRUE(table.insert("db/LOCK"));
}

TEST_F(LockTableTest, RemoveOfUnlockedNameIsNoOp) {
    adb::LockTable table;
    table.remove("never-inserted");

    // The removal must not have reserved the name.
    EXPECT_TRUE(table.insert("never-inserted"));
}

// Under contention exactly one thread may win the lock for a name, so a
// daemon racing itself cannot double-open a database.
TEST_F(LockTableTest, ConcurrentInsertAdmitsExactlyOneWinner) {
    constexpr int kThreads = 16;
    adb::LockTable table;
    std::atomic<int> winners{0};

    std::thread threads[kThreads];
    for (auto &t : threads) {
        t = std::thread([&]() {
            if (table.insert("db/LOCK")) { winners.fetch_add(1); }
        });
    }
    for (auto &t : threads) { t.join(); }

    EXPECT_EQ(1, winners.load());
    EXPECT_FALSE(table.insert("db/LOCK"));
}
