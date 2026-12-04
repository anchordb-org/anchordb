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

#include <cache/detail/ring.h>

#include "test_utils.h"
#include <gtest/gtest.h>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

struct RingTest : testing::Test {
    // The ring stores pointers to caller-owned handles; it never frees them.
    // The handle must carry its own key/hash because remove-by-handle and
    // insert_before/after derive the index key from the handle.
    adb::ClockProHandle *make_handle(std::string_view key, uint64_t hash) {
        adb::HashedKey hashed = make_key(key, hash);
        auto handle = std::make_unique<adb::ClockProHandle>();
        handle->key_view = hashed.key;
        handle->hash = hash;
        owned_.push_back(std::move(handle));
        return owned_.back().get();
    }

    std::vector<std::string> keys_in_ring() const {
        std::vector<std::string> keys;
        if (ring.head() == nullptr) { return keys; }
        adb::ClockProHandle *curr = ring.head();
        do {
            keys.emplace_back(curr->key());
            curr = curr->next;
        } while (curr != ring.head());
        return keys;
    }

    std::vector<std::unique_ptr<adb::ClockProHandle>> owned_;
    adb::Ring ring;
};

} // namespace

TEST_F(RingTest, StartsEmpty) {
    EXPECT_TRUE(ring.is_empty());
    EXPECT_EQ(ring.size(), 0u);
    EXPECT_EQ(ring.head(), nullptr);
    EXPECT_FALSE(ring.contains(make_key("a", 1)));
}

TEST_F(RingTest, PushBackBuildsCircularList) {
    adb::ClockProHandle *a = make_handle("a", 1);
    adb::ClockProHandle *b = make_handle("b", 2);
    ring.push_back(make_key("a", 1), a);
    ring.push_back(make_key("b", 2), b);

    EXPECT_EQ(ring.size(), 2u);
    EXPECT_EQ(ring.head(), a);
    EXPECT_EQ(a->next, b);
    EXPECT_EQ(b->next, a); // circular
    EXPECT_EQ(a->prev, b);
    EXPECT_EQ(b->prev, a);
    EXPECT_EQ(ring.get(make_key("a", 1)), a);
    EXPECT_EQ(ring.get(make_key("b", 2)), b);
}

TEST_F(RingTest, DuplicateKeyIsIgnored) {
    adb::ClockProHandle *a = make_handle("a", 1);
    adb::ClockProHandle *a2 = make_handle("a", 1);
    ring.push_back(make_key("a", 1), a);
    ring.push_back(make_key("a", 1), a2);

    EXPECT_EQ(ring.size(), 1u);
    EXPECT_EQ(ring.get(make_key("a", 1)), a);
}

TEST_F(RingTest, InsertBeforeAndAfter) {
    adb::ClockProHandle *a = make_handle("a", 1);
    adb::ClockProHandle *b = make_handle("b", 2);
    adb::ClockProHandle *c = make_handle("c", 3);
    ring.push_back(make_key("a", 1), a);

    ring.insert_after(a, b);
    ring.insert_before(a, c);

    EXPECT_EQ(ring.size(), 3u);
    // Ring: c -> a -> b -> c. Walking from head_ (a) yields a, b, c.
    EXPECT_EQ(keys_in_ring(), (std::vector<std::string>{"a", "b", "c"}));
    EXPECT_EQ(ring.head(), a);
    EXPECT_EQ(c->next, a);
    EXPECT_EQ(a->prev, c);
    EXPECT_EQ(a->next, b);
}

TEST_F(RingTest, RemoveHeadAdvancesHead) {
    adb::ClockProHandle *a = make_handle("a", 1);
    adb::ClockProHandle *b = make_handle("b", 2);
    ring.push_back(make_key("a", 1), a);
    ring.push_back(make_key("b", 2), b);

    ring.remove(make_key("a", 1));

    EXPECT_EQ(ring.size(), 1u);
    EXPECT_EQ(ring.head(), b);
    EXPECT_EQ(b->next, b); // now a one-node ring
    EXPECT_FALSE(ring.contains(make_key("a", 1)));
}

TEST_F(RingTest, RemoveLastHandleEmptiesRing) {
    adb::ClockProHandle *a = make_handle("a", 1);
    ring.push_back(make_key("a", 1), a);

    ring.remove(make_key("a", 1));

    EXPECT_TRUE(ring.is_empty());
    EXPECT_EQ(ring.size(), 0u);
    EXPECT_EQ(ring.head(), nullptr);
}

TEST_F(RingTest, RemoveByHandle) {
    adb::ClockProHandle *a = make_handle("a", 1);
    adb::ClockProHandle *b = make_handle("b", 2);
    ring.push_back(make_key("a", 1), a);
    ring.push_back(make_key("b", 2), b);

    ring.remove(b);

    EXPECT_EQ(ring.size(), 1u);
    EXPECT_FALSE(ring.contains(make_key("b", 2)));
    EXPECT_TRUE(ring.contains(make_key("a", 1)));
}

TEST_F(RingTest, RemoveNullHandleIsNoOp) {
    ring.remove(static_cast<adb::ClockProHandle *>(nullptr));
    EXPECT_TRUE(ring.is_empty());
}

TEST_F(RingTest, StepWalksAroundRing) {
    adb::ClockProHandle *a = make_handle("a", 1);
    adb::ClockProHandle *b = make_handle("b", 2);
    ring.push_back(make_key("a", 1), a);
    ring.push_back(make_key("b", 2), b);

    // A null hand starts at the head; otherwise step advances one node.
    EXPECT_EQ(ring.step(nullptr), a);
    EXPECT_EQ(ring.step(a), b);
    EXPECT_EQ(ring.step(b), a);
}

TEST_F(RingTest, ClearResetsRingWithoutFreeingHandles) {
    adb::ClockProHandle *a = make_handle("a", 1);
    adb::ClockProHandle *b = make_handle("b", 2);
    ring.push_back(make_key("a", 1), a);
    ring.push_back(make_key("b", 2), b);

    ring.clear();

    EXPECT_TRUE(ring.is_empty());
    EXPECT_FALSE(ring.contains(make_key("a", 1)));
    // Handles are still owned by the test and get freed by ~Ring at scope end.
}

TEST_F(RingTest, MoveConstructTransfersNodes) {
    adb::ClockProHandle *a = make_handle("a", 1);
    ring.push_back(make_key("a", 1), a);

    adb::Ring moved(std::move(ring));

    EXPECT_EQ(moved.size(), 1u);
    EXPECT_TRUE(moved.contains(make_key("a", 1)));
    EXPECT_TRUE(ring.is_empty());
}

TEST_F(RingTest, MoveAssignTransfersNodes) {
    adb::ClockProHandle *a = make_handle("a", 1);
    ring.push_back(make_key("a", 1), a);

    adb::Ring other;
    other = std::move(ring);

    EXPECT_EQ(other.size(), 1u);
    EXPECT_TRUE(other.contains(make_key("a", 1)));
    EXPECT_TRUE(ring.is_empty());
}
