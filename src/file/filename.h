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

// Suffix matching is case-insensitive on Windows, case-sensitive on POSIX.
#if defined(_WIN32)
inline constexpr bool kFilenameCaseInsensitive = true;
#else
inline constexpr bool kFilenameCaseInsensitive = false;
#endif

enum class FileType : uint8_t {
    kLogFile = 0,    // <db>/<number>-log.andb     write-ahead log
    kTableDataFile,  // <db>/<number>-data.andb    SSTable data
    kTableIndexFile, // <db>/<number>-index.andb   SSTable index
    kVLogFile,       // <db>/<number>-vlog.andb    WiscKey value log
    kDescriptorFile, // <db>/MANIFEST-<number>     version edit log
    kTempFile,       // <db>/<number>-tmp.andb     temporary file
    kCurrentFile,    // <db>/CURRENT               points at the live MANIFEST
    kLockFile,       // <db>/LOCK                  single-process lock
    kInfoLogFile,    // <db>/LOG                   human-readable info log
};

// Builds "<dbname>/<number zero-padded to 6><suffix>".
std::string make_filename(std::string_view dbname, uint64_t number, std::string_view suffix);

// Numbered file builders.
std::string log_filename(std::string_view dbname, uint64_t number);
std::string table_data_filename(std::string_view dbname, uint64_t number);
std::string table_index_filename(std::string_view dbname, uint64_t number);
std::string vlog_filename(std::string_view dbname, uint64_t number);
std::string descriptor_filename(std::string_view dbname, uint64_t number);
std::string temp_filename(std::string_view dbname, uint64_t number);

// Singleton file builders.
std::string current_filename(std::string_view dbname);
std::string lock_filename(std::string_view dbname);
std::string infolog_filename(std::string_view dbname);

// Dispatches to the builder for `type`; returns an empty string for an unknown type.
std::string filename(std::string_view dbname, uint64_t number, FileType type);

// Recovers (number, type) from a generated file name, ignoring directories.
// Returns false if the name matches no known pattern.
bool parse_filename(std::string_view filename, uint64_t *number, FileType *type);

// Returns the directory part of `path`, or "." if there is no separator.
std::string dirname(std::string_view path);

} // namespace ANCHORDB_NAMESPACE
