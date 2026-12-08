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

#include "file/filename.h"
#include "test_utils.h"
#include <cstdint>
#include <gtest/gtest.h>
#include <string>

namespace {

// Every builder is exercised through this fixture so the expected layout
// ("<dbname>/<six-digit number><suffix>") is asserted in one place.
struct FilenameTest : testing::Test {
    // Joins a name onto the test's database directory.
    static std::string in_db(std::string_view name) { return "db/" + std::string(name); }
};

} // namespace

TEST_F(FilenameTest, StartsWithNoPrefixForEmptyDbname) {
    EXPECT_EQ("000001-Log.adb", adb::log_filename("", 1));
    EXPECT_EQ("CURRENT", adb::current_filename(""));
    EXPECT_EQ("MANIFEST-000001", adb::descriptor_filename("", 1));
}

TEST_F(FilenameTest, NumberedBuildersZeroPadToSix) {
    EXPECT_EQ(in_db("000007-Log.adb"), adb::log_filename("db", 7));
    EXPECT_EQ(in_db("000000-Data.adb"), adb::table_data_filename("db", 0));
    EXPECT_EQ(in_db("123456-Index.adb"), adb::table_index_filename("db", 123456));
    EXPECT_EQ(in_db("000042-Summary.adb"), adb::table_summary_filename("db", 42));
    EXPECT_EQ(in_db("000042-Filter.adb"), adb::table_filter_filename("db", 42));
    EXPECT_EQ(in_db("000009-Vlog.adb"), adb::vlog_filename("db", 9));
    EXPECT_EQ(in_db("000003-Tmp.adb"), adb::temp_filename("db", 3));
}

TEST_F(FilenameTest, NumbersWiderThanSixDigitsAreNotTruncated) {
    EXPECT_EQ(in_db("1234567-Log.adb"), adb::log_filename("db", 1234567));
    EXPECT_EQ(in_db("18446744073709551615-Log.adb"), adb::log_filename("db", UINT64_MAX));
}

TEST_F(FilenameTest, SingletonFiles) {
    EXPECT_EQ(in_db("CURRENT"), adb::current_filename("db"));
    EXPECT_EQ(in_db("LOCK"), adb::lock_filename("db"));
    EXPECT_EQ(in_db("LOG"), adb::infolog_filename("db"));
}

// A dbname that already ends in a separator must not gain a second one.
// Windows callers commonly pass "C:\\db\\".
TEST_F(FilenameTest, TrailingSeparatorIsNotDoubled) {
    EXPECT_EQ(in_db("000001-Log.adb"), adb::log_filename("db/", 1));
    EXPECT_EQ("C:\\db\\000001-Log.adb", adb::log_filename("C:\\db\\", 1));
    EXPECT_EQ(in_db("CURRENT"), adb::current_filename("db/"));
}

TEST_F(FilenameTest, FilenameDispatchesOnType) {
    EXPECT_EQ(adb::log_filename("db", 1), adb::filename("db", 1, adb::FileType::kLogFile));
    EXPECT_EQ(adb::descriptor_filename("db", 1), adb::filename("db", 1, adb::FileType::kDescriptorFile));
    EXPECT_EQ(adb::current_filename("db"), adb::filename("db", 1, adb::FileType::kCurrentFile));
    EXPECT_EQ(adb::lock_filename("db"), adb::filename("db", 1, adb::FileType::kLockFile));
}

TEST_F(FilenameTest, ParseRoundTripsEveryNumberedType) {
    const adb::FileType types[] = {
        adb::FileType::kLogFile,          adb::FileType::kTableDataFile,   adb::FileType::kTableIndexFile,
        adb::FileType::kTableSummaryFile, adb::FileType::kTableFilterFile, adb::FileType::kVLogFile,
        adb::FileType::kTempFile,         adb::FileType::kDescriptorFile,
    };
    for (adb::FileType type : types) {
        uint64_t number = 0;
        adb::FileType parsed = adb::FileType::kCurrentFile;
        ASSERT_TRUE(adb::parse_filename(adb::filename("db", 4242, type), &number, &parsed));
        EXPECT_EQ(4242u, number);
        EXPECT_EQ(type, parsed);
    }
}

TEST_F(FilenameTest, ParseRoundTripsSingletonTypes) {
    for (adb::FileType type : {adb::FileType::kCurrentFile, adb::FileType::kLockFile, adb::FileType::kInfoLogFile}) {
        uint64_t number = 0;
        adb::FileType parsed = adb::FileType::kLogFile;
        ASSERT_TRUE(adb::parse_filename(adb::filename("db", 99, type), &number, &parsed));
        EXPECT_EQ(0u, number);
        EXPECT_EQ(type, parsed);
    }
}

// CURRENT holds a bare name with no directory prefix.
TEST_F(FilenameTest, ParseAcceptsBareManifestName) {
    uint64_t number = 0;
    adb::FileType type = adb::FileType::kCurrentFile;
    ASSERT_TRUE(adb::parse_filename("MANIFEST-000305", &number, &type));
    EXPECT_EQ(305u, number);
    EXPECT_EQ(adb::FileType::kDescriptorFile, type);
}

TEST_F(FilenameTest, ParseStripsWhicheverSeparatorTheHostUsed) {
    uint64_t number = 0;
    adb::FileType type = adb::FileType::kCurrentFile;
    ASSERT_TRUE(adb::parse_filename("db/000005-Log.adb", &number, &type));
    EXPECT_EQ(adb::FileType::kLogFile, type);

    number = 0;
    ASSERT_TRUE(adb::parse_filename("C:\\db\\000006-Log.adb", &number, &type));
    EXPECT_EQ(6u, number);
    EXPECT_EQ(adb::FileType::kLogFile, type);
}

// dirname() accepts both separator flavours, matching parse_filename(), so a
// path generated on one platform can be split on the other.
TEST_F(FilenameTest, DirnameSplitsBothSeparatorFlavours) {
    EXPECT_EQ("db", adb::dirname("db/000001-Log.adb"));
    EXPECT_EQ("C:\\db", adb::dirname("C:\\db\\000006-Log.adb"));
    EXPECT_EQ("C:\\db", adb::dirname("C:\\db/000006-Log.adb"));
    EXPECT_EQ("a/b", adb::dirname("a/b/c"));
    EXPECT_EQ("db", adb::dirname(adb::log_filename("db/", 1)));
}

TEST_F(FilenameTest, DirnameWithoutDirectoryIsCurrentDirectory) {
    EXPECT_EQ(".", adb::dirname("000001-Log.adb"));
    EXPECT_EQ(".", adb::dirname(""));
}

// A separator at the root must survive; dropping it would leave the empty
// string, which cannot be opened.
TEST_F(FilenameTest, DirnameKeepsRootSeparator) {
    EXPECT_EQ("/", adb::dirname("/000001-Log.adb"));
    EXPECT_EQ("C:\\", adb::dirname("C:\\000001-Log.adb"));
}

TEST_F(FilenameTest, ParseRejectsUnknownOrMalformedNames) {
    uint64_t number = 0;
    adb::FileType type = adb::FileType::kCurrentFile;
    EXPECT_FALSE(adb::parse_filename("db/000001-Foo.adb", &number, &type));
    EXPECT_FALSE(adb::parse_filename("db/Log.adb", &number, &type));
    EXPECT_FALSE(adb::parse_filename("db/000001-Log.adb.bak", &number, &type));
    EXPECT_FALSE(adb::parse_filename("MANIFEST-abc", &number, &type));
    EXPECT_FALSE(adb::parse_filename("MANIFEST-000001x", &number, &type));
    EXPECT_FALSE(adb::parse_filename("", &number, &type));
    EXPECT_FALSE(adb::parse_filename("db/000001-Log.adb", nullptr, &type));
    EXPECT_FALSE(adb::parse_filename("db/000001-Log.adb", &number, nullptr));
}

// The suffix policy is platform specific: Windows filesystems are
// case-insensitive, so a directory listing may report a different case.
TEST_F(FilenameTest, SuffixCaseFollowsPlatformPolicy) {
    uint64_t number = 0;
    adb::FileType type = adb::FileType::kCurrentFile;
    const bool parsed = adb::parse_filename("db/000001-LOG.ADB", &number, &type);
    if (adb::kFilenameCaseInsensitive) {
        ASSERT_TRUE(parsed);
        EXPECT_EQ(1u, number);
        EXPECT_EQ(adb::FileType::kLogFile, type);
    } else {
        EXPECT_FALSE(parsed);
    }
}
