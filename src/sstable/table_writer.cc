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

#include "anchordb/anchordb_namespace.h"
#include "anchordb/status.h"
#include "sstable/data_writer.h"
#include "sstable/index_writer.h"
#include "table_writer.h"
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

namespace ANCHORDB_NAMESPACE {

TableWriter::TableWriter(Env *env, const std::string &data_filename, const std::string &index_filename,
                         const Comparator &comparator, const Compressor &index_compressor,
                         const Compressor &data_compressor, const Filter &filter, int index_compression_level,
                         int data_compression_level, size_t index_block_size, size_t data_block_size,
                         size_t max_key_size, size_t index_buffer_size, size_t data_buffer_size)
    : comparator_(comparator), env_(env), data_filename_(data_filename), index_filename_(index_filename),
      index_compression_level_(index_compression_level), data_compression_level_(data_compression_level) {
    if (comparator_.compare == nullptr) { comparator_ = new_byte_wise_comparator(); }
    if (env_ == nullptr) {
        status_ = Status::invalid_argument("TableWriter: null env");
        return;
    }
    if (data_filename_.empty() || index_filename_.empty()) {
        status_ = Status::invalid_argument("TableWriter: missing data or index file name");
        return;
    }

    data_writer_ = new DataWriter(env_, data_filename_, data_buffer_size, data_compressor, data_compression_level_,
                                  data_block_size, max_key_size);
    if (!data_writer_->status().is_ok()) {
        status_ = data_writer_->status();
        delete data_writer_;
        data_writer_ = nullptr;
        return;
    }
    data_created_ = true;

    index_writer_ = new IndexWriter(env_, index_filename_, index_buffer_size, index_compressor, filter,
                                    index_compression_level_, index_block_size, max_key_size);
    if (!index_writer_->status().is_ok()) {
        status_ = index_writer_->status();
        delete index_writer_;
        index_writer_ = nullptr;
        return;
    }
    index_created_ = true;
}

TableWriter::~TableWriter() {
    if (!finished_ && !aborted_) { abort(); }
    delete index_writer_;
    delete data_writer_;
}

void TableWriter::add_inline(std::string_view key, std::string_view value, uint64_t timestamp) {
    if (!status_.is_ok() || finished_ || aborted_) { return; }
    if (!check_order_(key, timestamp)) { return; }
    append_data_record_(key, EntryType::Inline, timestamp, value, nullptr);
}

void TableWriter::add_blob(std::string_view key, const BlobHandle &handle, uint64_t timestamp) {
    if (!status_.is_ok() || finished_ || aborted_) { return; }
    if (!check_order_(key, timestamp)) { return; }
    append_data_record_(key, EntryType::Blob, timestamp, std::string_view(), &handle);
}

void TableWriter::add_tombstone(std::string_view key, uint64_t timestamp) {
    if (!status_.is_ok() || finished_ || aborted_) { return; }
    if (!check_order_(key, timestamp)) { return; }

    if (pending_.empty()) {
        append_index_entry_(key, EntryType::Tombstone, timestamp, 0, 0, 0);
        if (!status_.is_ok()) { return; }
    } else {
        PendingEntry entry;
        entry.key.assign(key);
        entry.type = EntryType::Tombstone;
        entry.timestamp = timestamp;
        pending_.push_back(std::move(entry));
    }
    note_entry_(key, timestamp);
}

bool TableWriter::check_order_(std::string_view key, uint64_t timestamp) {
    if (entry_count_ == 0) { return true; }

    const int cmp = comparator_.compare(key, last_key_);
    if (cmp < 0) {
        status_ = Status::invalid_argument("TableWriter: keys must be added in ascending order");
        return false;
    }
    if (cmp == 0 && timestamp > last_timestamp_) {
        status_ = Status::invalid_argument("TableWriter: timestamps must decrease for equal keys");
        return false;
    }
    return true;
}

void TableWriter::note_entry_(std::string_view key, uint64_t timestamp) {
    if (entry_count_ == 0) {
        smallest_key_.assign(key);
        min_ts_ = timestamp;
        max_ts_ = timestamp;
    }
    largest_key_.assign(key);
    if (timestamp < min_ts_) { min_ts_ = timestamp; }
    if (timestamp > max_ts_) { max_ts_ = timestamp; }

    last_key_.assign(key);
    last_timestamp_ = timestamp;
    ++entry_count_;
}

void TableWriter::append_index_entry_(std::string_view key, EntryType type, uint64_t timestamp, uint64_t block_offset,
                                      uint64_t block_size, uint32_t slot_index) {
    index_writer_->add(key, type, timestamp, block_offset, block_size, slot_index);
    if (!index_writer_->status().is_ok()) { status_ = index_writer_->status(); }
}

void TableWriter::append_data_record_(std::string_view key, EntryType type, uint64_t timestamp, std::string_view value,
                                      const BlobHandle *blob) {
    const size_t blocks_before = data_writer_->block_count();
    if (blob != nullptr) {
        data_writer_->add_blob(key, *blob);
    } else {
        data_writer_->add_inline(key, value);
    }
    if (!data_writer_->status().is_ok()) {
        status_ = data_writer_->status();
        return;
    }

    // A full block was flushed to make room for this record; its pending index
    // entries now have a fixed location to point at.
    if (data_writer_->block_count() != blocks_before) {
        emit_pending_(data_writer_->last_block_offset(), data_writer_->last_block_size());
        if (!status_.is_ok()) { return; }
    }

    PendingEntry entry;
    entry.key.assign(key);
    entry.type = type;
    entry.timestamp = timestamp;
    entry.slot_index = current_slot_++;
    pending_.push_back(std::move(entry));
    note_entry_(key, timestamp);
}

void TableWriter::emit_pending_(uint64_t block_offset, uint64_t block_size) {
    for (const PendingEntry &entry : pending_) {
        if (entry.type == EntryType::Tombstone) {
            append_index_entry_(entry.key, entry.type, entry.timestamp, 0, 0, 0);
        } else {
            append_index_entry_(entry.key, entry.type, entry.timestamp, block_offset, block_size, entry.slot_index);
        }
        if (!status_.is_ok()) { return; }
    }
    pending_.clear();
    current_slot_ = 0;
}

void TableWriter::flush_pending_() {
    data_writer_->flush();
    if (!data_writer_->status().is_ok()) {
        status_ = data_writer_->status();
        return;
    }
    if (pending_.empty()) { return; }
    emit_pending_(data_writer_->last_block_offset(), data_writer_->last_block_size());
}

void TableWriter::finish() {
    if (!status_.is_ok() || finished_ || aborted_) { return; }

    flush_pending_();
    if (!status_.is_ok()) { return; }

    data_writer_->finish();
    if (!data_writer_->status().is_ok()) {
        status_ = data_writer_->status();
        return;
    }

    index_writer_->finish();
    if (!index_writer_->status().is_ok()) {
        status_ = index_writer_->status();
        return;
    }

    finished_ = true;
}

void TableWriter::abort() {
    if (finished_ || aborted_) { return; }

    delete index_writer_;
    index_writer_ = nullptr;
    delete data_writer_;
    data_writer_ = nullptr;

    if (data_created_ && env_ != nullptr) { (void)env_->remove_file(data_filename_); }
    if (index_created_ && env_ != nullptr) { (void)env_->remove_file(index_filename_); }
    data_created_ = false;
    index_created_ = false;
    aborted_ = true;
    pending_.clear();
}

} // namespace ANCHORDB_NAMESPACE
