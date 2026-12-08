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
#include "util/aligned_buffer.h"
#include <cstring>
#include <gtest/gtest.h>
#include <string_view>

namespace {

struct AlignedBufferTest : testing::Test {
    static bool equals(const adb::AlignedBuffer &buf, std::string_view expected) {
        return buf.current_size() == expected.size() && std::memcmp(buf.data(), expected.data(), expected.size()) == 0;
    }
};

} // namespace

TEST_F(AlignedBufferTest, StartsEmpty) {
    adb::AlignedBuffer buf;
    EXPECT_EQ(buf.capacity(), 0u);
    EXPECT_FALSE(buf.is_allocated());
}

TEST_F(AlignedBufferTest, GrowsAndShrinksPreservingContents) {
    adb::AlignedBuffer buf;
    ASSERT_TRUE(buf.re_allocate(4096));
    ASSERT_EQ(buf.append("abc", 3), 3u);

    ASSERT_TRUE(buf.re_allocate(8192, true));
    EXPECT_EQ(buf.capacity(), 8192u);
    EXPECT_TRUE(equals(buf, "abc"));

    ASSERT_TRUE(buf.re_allocate(4096, true));
    EXPECT_EQ(buf.capacity(), 4096u);
    EXPECT_TRUE(equals(buf, "abc"));
}

TEST_F(AlignedBufferTest, SameRoundedCapacityDoesNotReallocate) {
    adb::AlignedBuffer buf;
    ASSERT_TRUE(buf.re_allocate(4096));
    ASSERT_EQ(buf.append("abc", 3), 3u);
    char *const original = buf.data();

    ASSERT_TRUE(buf.re_allocate(100));
    EXPECT_EQ(buf.data(), original);
    EXPECT_EQ(buf.capacity(), 4096u);
    EXPECT_TRUE(equals(buf, "abc"));
}

TEST_F(AlignedBufferTest, GrowWithoutCopyResetsLogicalSize) {
    adb::AlignedBuffer buf;
    ASSERT_TRUE(buf.re_allocate(4096));
    ASSERT_EQ(buf.append("abc", 3), 3u);

    ASSERT_TRUE(buf.re_allocate(8192, false));
    EXPECT_EQ(buf.capacity(), 8192u);
    EXPECT_EQ(buf.current_size(), 0u);
}

TEST_F(AlignedBufferTest, CopyWindowIsClampedToSizeAndCapacity) {
    adb::AlignedBuffer buf;
    ASSERT_TRUE(buf.re_allocate(4096));
    ASSERT_EQ(buf.append("wxyz", 4), 4u);

    ASSERT_TRUE(buf.re_allocate(4096, true, 1, 100));
    EXPECT_TRUE(equals(buf, "xyz"));

    ASSERT_TRUE(buf.re_allocate(8192, true, 1, 2));
    EXPECT_TRUE(equals(buf, "yz"));
}

TEST_F(AlignedBufferTest, ShrinkToZeroReleases) {
    adb::AlignedBuffer buf;
    ASSERT_TRUE(buf.re_allocate(4096));
    ASSERT_EQ(buf.append("abc", 3), 3u);

    ASSERT_TRUE(buf.re_allocate(0));
    EXPECT_EQ(buf.capacity(), 0u);
    EXPECT_FALSE(buf.is_allocated());
}

TEST_F(AlignedBufferTest, InvalidCopyOffsetLeavesBufferUntouched) {
    adb::AlignedBuffer buf;
    ASSERT_TRUE(buf.re_allocate(4096));
    ASSERT_EQ(buf.append("q", 1), 1u);

    EXPECT_FALSE(buf.re_allocate(8192, true, 99, 1));
    EXPECT_EQ(buf.capacity(), 4096u);
    EXPECT_TRUE(equals(buf, "q"));
}
