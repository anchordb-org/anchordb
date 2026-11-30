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
#include "anchordb/comparator.h"
#include "anchordb/compressor.h"
#include "anchordb/filter.h"
#include "anchordb/status.h"
#include "db/db_format.h"
#include "file/file_meta.h"
#include "sstable/data_block.h"
#include "sstable/data_record.h"
#include "sstable/filter.h"
#include "sstable/index_block.h"
#include "sstable/summary.h"
#include "sstable/table_file_set.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ANCHORDB_NAMESPACE {

class Env;
class WritableFileWriter;

// Orchestrates the four SSTable files (-Data.adb, -Index.adb, -Summary.adb,
// -Filter.adb); see SSTABLE_FORMAT.md for their layout.
//
// Keys are user keys.  Entries must arrive in index order (user key ascending,
// timestamp descending for equal keys); add() returns Status::invalid_argument
// when that is violated.
//
// Inline and tombstone entries are buffered into data blocks; blob entries are
// never written to -Data.adb because the DB layer has already stored the value
// in the vLog.  Only the blob's record-level handle goes into the index slot.
//
// The builder owns the output files.  finish() writes and syncs everything and
// closes the files; abort() closes and removes the partial files.  Atomic
// publication is the caller's responsibility.
//
// File-operation errors are sticky; logical rejections (ordering, oversized
// keys) do not poison the builder.
class TableBuilder {
  public:
    // Opens -Data.adb and -Index.adb under `files`.  A null comparator falls
    // back to bytewise ordering, a null compressor stores index blocks verbatim,
    // and a null filter disables -Filter.adb.  Check status() after
    // construction; a failed open leaves the builder unusable.
    TableBuilder(Env *env, const TableFileSet &files, const Comparator &comparator, const Compressor &compressor,
                 int compression_level, size_t block_size, const Compressor &data_compressor,
                 int data_compression_level, size_t data_block_size, size_t max_key_size, const Filter &filter,
                 size_t writable_file_buf_size = kWritableFileBufSize);

    ~TableBuilder();

    TableBuilder(const TableBuilder &) = delete;
    TableBuilder &operator=(const TableBuilder &) = delete;

    // Appends one entry.  For Inline and Tombstone, `value` is the raw value
    // and goes into the current data block.  For Blob, `value` is the memtable's
    // encoded BlobHandle and only the index slot is written; the pending data
    // block is flushed first so index entries stay in key order.
    // EntryType::Compressed is vLog-only and is rejected here.
    Status add(std::string_view key, std::string_view value, EntryType type, uint64_t timestamp);

    // Appends one blob entry from an already-decoded handle; only the index
    // entry is written.
    Status add_blob(std::string_view key, const BlobHandle &handle, uint64_t timestamp);

    // Flushes the trailing data and index blocks, syncs both streams, writes
    // -Summary.adb and -Filter.adb, and closes all files.  Idempotent on
    // success.
    Status finish();

    // Closes and removes every output file created so far; no-op after a
    // successful finish().
    void abort();

    // Sticky status: non-ok once an output operation has failed.
    const Status &status() const { return status_; }

    bool finished() const { return finished_; }
    bool empty() const { return entry_count_ == 0; }

    // Number of entries accepted by add()/add_blob().
    size_t entry_count() const { return entry_count_; }
    // Number of index blocks sealed and written to -Index.adb.
    size_t block_count() const { return block_count_; }

    // Bytes written to -Data.adb (framed data blocks).
    uint64_t data_size() const { return data_size_; }
    // Bytes written to -Index.adb (stored block segments).
    uint64_t index_size() const { return index_size_; }
    // Encoded size of the summary built so far.
    uint64_t summary_size() const { return summary_.byte_size(); }
    // Bytes written to -Filter.adb; zero when filtering is disabled.
    uint64_t filter_size() const { return filter_size_; }

    // User-key range of the accepted entries.  Empty until the first add.
    std::string_view smallest_key() const { return smallest_key_; }
    std::string_view largest_key() const { return largest_key_; }

    // Timestamp range of the accepted entries.
    uint64_t min_ts() const { return min_ts_; }
    uint64_t max_ts() const { return max_ts_; }

  private:
    // Opens -Data.adb and -Index.adb.
    Status open_files_(const size_t buffer_size);

    // Validates ordering and that the key fits in a fresh index block, so a
    // rejected entry writes no data record.
    Status check_addable_(std::string_view key, uint64_t timestamp) const;

    // Appends one index entry, sealing the current block first when it is full.
    Status append_index_(std::string_view key, const ValueHandle &handle, uint64_t timestamp);

    // Compresses and appends the current data block, then appends every pending
    // index entry pointing into it.
    Status flush_data_block_();

    // Records an accepted key for ordering, filtering, size accounting and the
    // key/timestamp range.
    void note_key_(std::string_view key, uint64_t timestamp);

    // Seals the current block, records it in the summary and appends it to
    // -Index.adb.
    Status emit_block_();

    // Writes and syncs `contents` to `filename`, storing the byte count in
    // *size_out.
    Status write_file_(const std::string &filename, std::string_view contents, uint64_t *size_out);

    // Writes -Filter.adb when a filter is configured; no-op otherwise.
    Status write_filter_();

    Comparator comparator_;
    Compressor compressor_;
    int compression_level_ = 0;
    Compressor data_compressor_;
    int data_compression_level_ = 0;
    IndexBlockBuilder block_writer_;
    DataBlockBuilder data_block_;
    SummaryBuilder summary_;
    FilterBuilder filter_builder_;

    // One buffered inline/tombstone entry waiting for its data block to be
    // appended.  Keys are copied because the memtable view is not stable.
    struct PendingEntry {
        std::string key;
        EntryType type = EntryType::Inline;
        uint64_t timestamp = 0;
        uint32_t in_block_offset = 0;
    };
    std::vector<PendingEntry> pending_;

    Env *env_ = nullptr;
    TableFileSet files_;
    // Owned output streams.
    WritableFileWriter *data_file_ = nullptr;
    WritableFileWriter *index_file_ = nullptr;

    // Scratch buffers for the block being emitted.
    std::string compressed_block_;
    std::string compressed_data_block_;
    std::string data_block_frame_;

    // Last accepted key/timestamp, used to enforce index ordering.  Only
    // meaningful once entry_count_ > 0 (an empty key is a legal key).
    std::string last_key_;
    uint64_t last_timestamp_ = 0;

    std::string smallest_key_;
    std::string largest_key_;
    uint64_t min_ts_ = 0;
    uint64_t max_ts_ = 0;

    size_t entry_count_ = 0;
    size_t block_count_ = 0;
    uint64_t data_size_ = 0;
    uint64_t index_size_ = 0;
    uint64_t filter_size_ = 0;

    Status status_;
    bool finished_ = false;
    bool aborted_ = false;
};

} // namespace ANCHORDB_NAMESPACE
