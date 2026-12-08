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
#include <cstdio>

#include "anchordb/anchordb_namespace.h"

namespace ANCHORDB_NAMESPACE {

namespace {

// Treats both separators as path delimiters independent of the host platform.
// Database directories are moved between machines and CURRENT records are
// plain text, so a name produced on Windows ('\\') must still parse on POSIX
// and vice versa.
constexpr bool is_separator(char c) { return c == '/' || c == '\\'; }

// Returns the view after the last path separator.  `name` may omit its
// directory entirely.
std::string_view basename_view(std::string_view name) {
    size_t i = name.size();
    while (i > 0 && !is_separator(name[i - 1])) { --i; }
    return name.substr(i);
}

// POSIX build: accepts either separator but emits kPathSeparator.
constexpr char kPathSeparator = '/';

// Matches a suffix against `suffix`, exactly on POSIX and case-insensitively
// when kFilenameCaseInsensitive is set (see file/filename.h).  Only ASCII
// A-Z is folded, which is all the suffixes use; any byte >= 0x80 is compared
// verbatim so multibyte U+FFFD and other UTF-8 sequences never alias.
bool suffix_equals(std::string_view rest, std::string_view suffix) {
    if (rest.size() != suffix.size()) { return false; }
    for (size_t i = 0; i < rest.size(); ++i) {
        unsigned char a = static_cast<unsigned char>(rest[i]);
        unsigned char b = static_cast<unsigned char>(suffix[i]);
        if (kFilenameCaseInsensitive && a < 0x80 && b < 0x80) {
            if (a >= 'A' && a <= 'Z') { a = static_cast<unsigned char>(a - 'A' + 'a'); }
            if (b >= 'A' && b <= 'Z') { b = static_cast<unsigned char>(b - 'A' + 'a'); }
        }
        if (a != b) { return false; }
    }
    return true;
}

// Appends the separator and `name` to `dbname`, or just `name` when `dbname`
// is empty.  A `dbname` that already ends in a separator (either flavour, so
// "C:\\db\\" and "C:/db/" both work) is not given a second one.
std::string join_path(std::string_view dbname, std::string_view name) {
    std::string result;
    result.reserve(dbname.size() + name.size() + 1);
    if (!dbname.empty()) {
        result.append(dbname.data(), dbname.size());
        if (!is_separator(dbname.back())) { result.push_back(kPathSeparator); }
    }
    result.append(name.data(), name.size());
    return result;
}

// Consumes a run of decimal digits from the front of *input, storing the value
// in *number.  Returns false if there is no leading digit or the value
// overflows.
bool consume_decimal_number(std::string_view *input, uint64_t *number) {
    uint64_t value = 0;
    size_t consumed = 0;
    for (char c : *input) {
        if (c < '0' || c > '9') { break; }
        const uint64_t digit = static_cast<uint64_t>(c - '0');
        if (value > (UINT64_MAX - digit) / 10) { return false; }
        value = value * 10 + digit;
        ++consumed;
    }
    if (consumed == 0) { return false; }
    *input = input->substr(consumed);
    *number = value;
    return true;
}

} // namespace

std::string dirname(std::string_view path) {
    // Walk back over the final component to the separator that precedes it.
    size_t separator = path.size();
    while (separator > 0 && !is_separator(path[separator - 1])) { --separator; }
    if (separator == 0) { return std::string("."); }

    // Drop the separator itself, but keep it when it is the root ("/x",
    // "C:\\x") so the result still names a directory that can be opened.
    size_t end = separator - 1;
    if (end == 0 || path[end - 1] == ':') { ++end; }
    return std::string(path.substr(0, end));
}

std::string make_filename(std::string_view dbname, uint64_t number, std::string_view suffix) {
    char buf[32];
    const int len = std::snprintf(buf, sizeof(buf), "%06llu", static_cast<unsigned long long>(number));
    std::string name(buf, static_cast<size_t>(len));
    name.append(suffix.data(), suffix.size());
    return join_path(dbname, name);
}

std::string log_filename(std::string_view dbname, uint64_t number) { return make_filename(dbname, number, "-Log.adb"); }

std::string table_data_filename(std::string_view dbname, uint64_t number) {
    return make_filename(dbname, number, "-Data.adb");
}

std::string table_index_filename(std::string_view dbname, uint64_t number) {
    return make_filename(dbname, number, "-Index.adb");
}

std::string table_summary_filename(std::string_view dbname, uint64_t number) {
    return make_filename(dbname, number, "-Summary.adb");
}

std::string table_filter_filename(std::string_view dbname, uint64_t number) {
    return make_filename(dbname, number, "-Filter.adb");
}

std::string vlog_filename(std::string_view dbname, uint64_t number) {
    return make_filename(dbname, number, "-Vlog.adb");
}

std::string descriptor_filename(std::string_view dbname, uint64_t number) {
    char buf[32];
    const int len = std::snprintf(buf, sizeof(buf), "MANIFEST-%06llu", static_cast<unsigned long long>(number));
    std::string name(buf, static_cast<size_t>(len));
    return join_path(dbname, name);
}

std::string temp_filename(std::string_view dbname, uint64_t number) {
    return make_filename(dbname, number, "-Tmp.adb");
}

std::string current_filename(std::string_view dbname) { return join_path(dbname, "CURRENT"); }

std::string lock_filename(std::string_view dbname) { return join_path(dbname, "LOCK"); }

std::string infolog_filename(std::string_view dbname) { return join_path(dbname, "LOG"); }

std::string filename(std::string_view dbname, uint64_t number, FileType type) {
    switch (type) {
    case FileType::kLogFile: return log_filename(dbname, number);
    case FileType::kTableDataFile: return table_data_filename(dbname, number);
    case FileType::kTableIndexFile: return table_index_filename(dbname, number);
    case FileType::kTableSummaryFile: return table_summary_filename(dbname, number);
    case FileType::kTableFilterFile: return table_filter_filename(dbname, number);
    case FileType::kVLogFile: return vlog_filename(dbname, number);
    case FileType::kDescriptorFile: return descriptor_filename(dbname, number);
    case FileType::kTempFile: return temp_filename(dbname, number);
    case FileType::kCurrentFile: return current_filename(dbname);
    case FileType::kLockFile: return lock_filename(dbname);
    case FileType::kInfoLogFile: return infolog_filename(dbname);
    }
    return std::string();
}

bool parse_filename(std::string_view filename, uint64_t *number, FileType *type) {
    if (number == nullptr || type == nullptr) { return false; }

    std::string_view rest = basename_view(filename);

    if (rest == "CURRENT") {
        *number = 0;
        *type = FileType::kCurrentFile;
        return true;
    }
    if (rest == "LOCK") {
        *number = 0;
        *type = FileType::kLockFile;
        return true;
    }
    if (rest == "LOG") {
        *number = 0;
        *type = FileType::kInfoLogFile;
        return true;
    }

    if (rest.starts_with("MANIFEST-")) {
        rest.remove_prefix(9);
        uint64_t num = 0;
        if (!consume_decimal_number(&rest, &num) || !rest.empty()) { return false; }
        *number = num;
        *type = FileType::kDescriptorFile;
        return true;
    }

    uint64_t num = 0;
    if (!consume_decimal_number(&rest, &num)) { return false; }
    if (suffix_equals(rest, "-Log.adb")) {
        *type = FileType::kLogFile;
    } else if (suffix_equals(rest, "-Data.adb")) {
        *type = FileType::kTableDataFile;
    } else if (suffix_equals(rest, "-Index.adb")) {
        *type = FileType::kTableIndexFile;
    } else if (suffix_equals(rest, "-Summary.adb")) {
        *type = FileType::kTableSummaryFile;
    } else if (suffix_equals(rest, "-Filter.adb")) {
        *type = FileType::kTableFilterFile;
    } else if (suffix_equals(rest, "-Vlog.adb")) {
        *type = FileType::kVLogFile;
    } else if (suffix_equals(rest, "-Tmp.adb")) {
        *type = FileType::kTempFile;
    } else {
        return false;
    }
    *number = num;
    return true;
}

} // namespace ANCHORDB_NAMESPACE
