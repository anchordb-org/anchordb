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

#pragma once

#include "anchordb/anchordb_namespace.h"
#include <cstdint>
#include <string>
#include <string_view>

namespace ANCHORDB_NAMESPACE {

// Whether parse_filename() matches suffixes case-insensitively.  Win32 is
// case-insensitive; POSIX is case-sensitive, where "000001-LOG.ADB" and
// "000001-Log.adb" are different files.
#if defined(_WIN32)
inline constexpr bool kFilenameCaseInsensitive = true;
#else
inline constexpr bool kFilenameCaseInsensitive = false;
#endif

// Logical role of a file inside a database directory.  The role fixes the
// file's suffix (or its whole name for singleton files) so a name is
// self-describing and can be classified again during recovery.
enum class FileType : uint8_t {
    kLogFile = 0,      // <db>/<number>-Log.adb     write-ahead log
    kTableDataFile,    // <db>/<number>-Data.adb    SSTable data
    kTableIndexFile,   // <db>/<number>-Index.adb   SSTable index
    kTableSummaryFile, // <db>/<number>-Summary.adb SSTable summary
    kVLogFile,         // <db>/<number>-Vlog.adb    WiscKey value log
    kDescriptorFile,   // <db>/MANIFEST-<number>    version edit log
    kTempFile,         // <db>/<number>-Tmp.adb     temporary file
    kCurrentFile,      // <db>/CURRENT              points at the live MANIFEST
    kLockFile,         // <db>/LOCK                 single-process lock
    kInfoLogFile,      // <db>/LOG                  human-readable info log
    kTableFilterFile,  // <db>/<number>-Filter.adb  SSTable key filter
};

// Builds "<dbname>/<number zero-padded to 6><suffix>".  An empty `dbname`
// writes no directory prefix, and a `dbname` already ending in a separator gets
// no second one.  Components are joined with '/', which Win32 accepts too.
// `suffix` is appended verbatim and should include its literal separator and
// extension, such as "-Log.adb".
std::string make_filename(std::string_view dbname, uint64_t number, std::string_view suffix);

// Numbered file builders.
std::string log_filename(std::string_view dbname, uint64_t number);
std::string table_data_filename(std::string_view dbname, uint64_t number);
std::string table_index_filename(std::string_view dbname, uint64_t number);
std::string table_summary_filename(std::string_view dbname, uint64_t number);
std::string table_filter_filename(std::string_view dbname, uint64_t number);
std::string vlog_filename(std::string_view dbname, uint64_t number);
std::string descriptor_filename(std::string_view dbname, uint64_t number);
std::string temp_filename(std::string_view dbname, uint64_t number);

// Singleton (fixed-name) file builders.
std::string current_filename(std::string_view dbname);
std::string lock_filename(std::string_view dbname);
std::string infolog_filename(std::string_view dbname);

// Dispatches to the builder for `type`.  Numbered types use `number`; singleton
// types ignore it.  Returns an empty string for an unrecognized type.
std::string filename(std::string_view dbname, uint64_t number, FileType type);

// Recovers the (number, type) encoded in a generated file name, ignoring any
// leading directory.  Accepts '/' and '\' as separators on all platforms.
// Suffix matching is case-insensitive on Windows, case-sensitive elsewhere.
// Returns false if the name matches no known pattern.
bool parse_filename(std::string_view filename, uint64_t *number, FileType *type);

// Returns the directory part of `path`, dropping the final component.  Both
// '/' and '\' count as separators.  If there is no separator, returns ".".
// Root separators are kept: "/x" yields "/" and "C:\\x" yields "C:\\".
// Trailing separators are kept too, so "db//Log" yields "db/".
std::string dirname(std::string_view path);

} // namespace ANCHORDB_NAMESPACE
