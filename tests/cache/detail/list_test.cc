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

#include <cache/detail/list.h>

#include "test_utils.h"
#include <gtest/gtest.h>
#include <string>
#include <string_view>
#include <vector>

namespace {

struct ListTest : testing::Test {
    // Walks the list from the head, collecting values in order.
    std::vector<std::string> values() const {
        std::vector<std::string> out;
        adb::List<std::string> copy = list;
        while (!copy.is_empty()) {
            out.push_back(copy.front());
            copy.pop_front();
        }
        return out;
    }

    adb::List<std::string> list;
};

} // namespace

TEST_F(ListTest, StartsEmpty) {
    EXPECT_TRUE(list.is_empty());
    EXPECT_EQ(list.size(), 0u);
    EXPECT_FALSE(list.contains(make_key("a", 1)));
    EXPECT_EQ(list.get(make_key("a", 1)), std::string{});
}

TEST_F(ListTest, PushBackAppendsInOrder) {
    list.push_back(make_key("a", 1), "alpha");
    list.push_back(make_key("b", 2), "beta");
    list.push_back(make_key("c", 3), "gamma");

    EXPECT_EQ(list.size(), 3u);
    EXPECT_EQ(values(), (std::vector<std::string>{"alpha", "beta", "gamma"}));
    EXPECT_EQ(list.front(), "alpha");
    EXPECT_EQ(list.back(), "gamma");
}

TEST_F(ListTest, PushFrontPrependsInReverseOrder) {
    list.push_front(make_key("a", 1), "alpha");
    list.push_front(make_key("b", 2), "beta");

    EXPECT_EQ(list.size(), 2u);
    EXPECT_EQ(values(), (std::vector<std::string>{"beta", "alpha"}));
}

TEST_F(ListTest, DuplicateKeyIsIgnored) {
    list.push_back(make_key("a", 1), "first");
    list.push_back(make_key("a", 1), "second");

    EXPECT_EQ(list.size(), 1u);
    EXPECT_EQ(list.get(make_key("a", 1)), "first");
}

TEST_F(ListTest, GetReturnsStoredValue) {
    list.push_back(make_key("a", 1), "alpha");
    EXPECT_EQ(list.get(make_key("a", 1)), "alpha");
    EXPECT_TRUE(list.contains(make_key("a", 1)));
}

TEST_F(ListTest, InsertBeforeAndAfter) {
    list.push_back(make_key("a", 1), "alpha");
    list.push_back(make_key("c", 3), "gamma");

    list.insert_after(make_key("a", 1), make_key("b", 2), "beta");
    list.insert_before(make_key("c", 3), make_key("c0", 30), "c0");

    EXPECT_EQ(values(), (std::vector<std::string>{"alpha", "beta", "c0", "gamma"}));
}

TEST_F(ListTest, InsertBeforeHeadBecomesNewFront) {
    list.push_back(make_key("a", 1), "alpha");
    list.insert_before(make_key("a", 1), make_key("z", 26), "zulu");

    EXPECT_EQ(list.front(), "zulu");
    EXPECT_EQ(list.size(), 2u);
}

TEST_F(ListTest, MoveToFront) {
    list.push_back(make_key("a", 1), "alpha");
    list.push_back(make_key("b", 2), "beta");
    list.push_back(make_key("c", 3), "gamma");

    list.move_to_front(make_key("c", 3));
    EXPECT_EQ(values(), (std::vector<std::string>{"gamma", "alpha", "beta"}));

    // Moving the head again is a no-op.
    list.move_to_front(make_key("c", 3));
    EXPECT_EQ(values(), (std::vector<std::string>{"gamma", "alpha", "beta"}));
}

TEST_F(ListTest, MoveToBack) {
    list.push_back(make_key("a", 1), "alpha");
    list.push_back(make_key("b", 2), "beta");
    list.push_back(make_key("c", 3), "gamma");

    list.move_to_back(make_key("a", 1));
    EXPECT_EQ(values(), (std::vector<std::string>{"beta", "gamma", "alpha"}));

    // Moving the tail again is a no-op.
    list.move_to_back(make_key("a", 1));
    EXPECT_EQ(values(), (std::vector<std::string>{"beta", "gamma", "alpha"}));
}

TEST_F(ListTest, PopFrontAndPopBack) {
    list.push_back(make_key("a", 1), "alpha");
    list.push_back(make_key("b", 2), "beta");
    list.push_back(make_key("c", 3), "gamma");

    list.pop_front();
    EXPECT_EQ(list.front(), "beta");
    EXPECT_FALSE(list.contains(make_key("a", 1)));

    list.pop_back();
    EXPECT_EQ(list.back(), "beta");
    EXPECT_FALSE(list.contains(make_key("c", 3)));

    EXPECT_EQ(list.size(), 1u);
}

TEST_F(ListTest, RemoveByKey) {
    list.push_back(make_key("a", 1), "alpha");
    list.push_back(make_key("b", 2), "beta");
    list.push_back(make_key("c", 3), "gamma");

    list.remove(make_key("b", 2));

    EXPECT_EQ(list.size(), 2u);
    EXPECT_FALSE(list.contains(make_key("b", 2)));
    EXPECT_EQ(values(), (std::vector<std::string>{"alpha", "gamma"}));
}

TEST_F(ListTest, ClearEmptiesList) {
    list.push_back(make_key("a", 1), "alpha");
    list.push_back(make_key("b", 2), "beta");

    list.clear();

    EXPECT_TRUE(list.is_empty());
    EXPECT_EQ(list.size(), 0u);
    EXPECT_FALSE(list.contains(make_key("a", 1)));
}

TEST_F(ListTest, CopyConstructPreservesOrder) {
    list.push_back(make_key("a", 1), "alpha");
    list.push_back(make_key("b", 2), "beta");

    adb::List<std::string> copy(list);

    EXPECT_EQ(copy.size(), 2u);
    EXPECT_EQ(copy.front(), "alpha");
    EXPECT_EQ(copy.back(), "beta");
    // Source is untouched.
    EXPECT_EQ(list.size(), 2u);
}

TEST_F(ListTest, CopyAssignReplacesContents) {
    list.push_back(make_key("a", 1), "alpha");

    adb::List<std::string> other;
    other.push_back(make_key("x", 24), "xray");
    other = list;

    EXPECT_EQ(other.size(), 1u);
    EXPECT_EQ(other.get(make_key("a", 1)), "alpha");
    EXPECT_FALSE(other.contains(make_key("x", 24)));
}

TEST_F(ListTest, MoveConstructTransfersNodes) {
    list.push_back(make_key("a", 1), "alpha");

    adb::List<std::string> moved(std::move(list));

    EXPECT_EQ(moved.size(), 1u);
    EXPECT_EQ(moved.get(make_key("a", 1)), "alpha");
    EXPECT_TRUE(list.is_empty());
}

TEST_F(ListTest, MoveAssignTransfersNodes) {
    list.push_back(make_key("a", 1), "alpha");

    adb::List<std::string> other;
    other.push_back(make_key("x", 24), "xray");
    other = std::move(list);

    EXPECT_EQ(other.size(), 1u);
    EXPECT_EQ(other.get(make_key("a", 1)), "alpha");
    EXPECT_TRUE(list.is_empty());
}
