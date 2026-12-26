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

#include "table_reader.h"
#include "anchordb/anchordb_namespace.h"
#include "anchordb/status.h"
#include "file/filename.h"
#include "sstable/data_block.h"
#include "sstable/index_block.h"
#include "sstable/vlog.h"
#include "util/coding.h"
#include "util/compressor_registry.h"
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

namespace ANCHORDB_NAMESPACE {

TableReader::TableReader(Env *env, const std::string &data_filename, const std::string &index_filename,
                         uint64_t table_id, BlockCache *block_cache, VlogReaderCache *vlog_cache,
                         const Comparator &comparator, CompressorRegistry *compressor_registry, const Filter &filter,
                         BatchReader *batch_reader)
    : env_(env), data_filename_(data_filename), table_id_(table_id), block_cache_(block_cache), vlog_cache_(vlog_cache),
      batch_reader_(batch_reader), comparator_(comparator), compressor_registry_(compressor_registry) {
    if (comparator_.compare == nullptr) { comparator_ = new_byte_wise_comparator(); }
    if (env_ == nullptr) {
        status_ = Status::invalid_argument("TableReader: null env");
        return;
    }
    if (block_cache_ == nullptr) {
        status_ = Status::invalid_argument("TableReader: null block cache");
        return;
    }
    if (vlog_cache_ == nullptr) {
        status_ = Status::invalid_argument("TableReader: null vlog reader cache");
        return;
    }
    if (data_filename_.empty() || index_filename.empty()) {
        status_ = Status::invalid_argument("TableReader: missing data or index file name");
        return;
    }

    data_reader_ = new DataReader(env_, data_filename_, table_id_, block_cache_, compressor_registry_, batch_reader_);
    if (!data_reader_->valid()) {
        status_ = data_reader_->status();
        return;
    }

    index_reader_ = new IndexReader(env_, index_filename, comparator_, compressor_registry_, filter, block_cache_,
                                    table_id_, batch_reader_);
    if (!index_reader_->valid()) {
        status_ = index_reader_->status();
        return;
    }

    valid_ = true;
    status_ = Status::ok();
}

TableReader::~TableReader() {
    abort_async();
    delete index_reader_;
    delete data_reader_;
}

void TableReader::abort_async() {
    if (index_reader_ != nullptr) { index_reader_->abort_lookup(); }
    if (data_reader_ != nullptr) { data_reader_->abort_read(); }
    reset_async_();
}

Status TableReader::read_entry_value_(const IndexBlockEntry &entry, std::string *value) const {
    value->clear();
    if (entry.type == EntryType::Tombstone) { return Status::ok(); }
    if (data_reader_ == nullptr) { return Status::corruption("TableReader: invalid table"); }

    const DataBlockLocator locator{entry.data_block_offset, entry.data_block_size, entry.data_slot_index};
    std::string raw;
    Status s = data_reader_->get(entry.key, locator, &raw);
    if (!s.is_ok()) { return s; }
    if (entry.type == EntryType::Blob) {
        BlobHandle handle;
        if (!DataBlockReader::decode_blob(raw, &handle)) {
            return Status::corruption("TableReader: invalid blob handle");
        }
        return read_blob_(entry, handle, value);
    }

    *value = std::move(raw);
    return Status::ok();
}

Status TableReader::read_blob_(const IndexBlockEntry &entry, const BlobHandle &handle, std::string *value) const {
    if (handle.size < kVlogEntryMinSize || handle.size > std::numeric_limits<size_t>::max()) {
        return Status::corruption("TableReader: invalid vlog record size", std::to_string(handle.size));
    }

    const std::string filename = vlog_filename(dirname(data_filename_), handle.file_id);
    VlogReaderCache::Handle reader;
    Status s = vlog_cache_->get(filename, &reader);
    if (!s.is_ok()) { return s; }

    std::string record;
    record.resize(static_cast<size_t>(handle.size));
    std::string_view view;
    s = reader.read(handle.offset, record.size(), &view, record.data());
    if (!s.is_ok()) { return s; }
    if (view.size() != record.size()) {
        return Status::corruption("TableReader: short vlog read", std::to_string(view.size()));
    }
    if (view.data() != record.data()) { record.assign(view.data(), view.size()); }

    ParsedVlogEntry parsed;
    s = parse_vlog(record, compressor_registry_, &parsed);
    if (!s.is_ok()) { return s; }
    if (parsed.key != entry.key) { return Status::corruption("TableReader: vlog record key mismatch"); }
    if (parsed.timestamp != entry.timestamp) {
        return Status::corruption("TableReader: vlog record timestamp mismatch");
    }

    *value = std::move(parsed.value);
    return Status::ok();
}

void TableReader::reset_async_() {
    async_state_ = AsyncState::Idle;
    async_status_ = Status::ok();
    async_key_.clear();
    async_entry_ = IndexBlockEntry();
}

Status TableReader::fail_async_(const Status &s) {
    async_status_ = s;
    async_state_ = AsyncState::Failed;
    return async_status_;
}

Status TableReader::prepare_index(std::string_view key) {
    if (async_state_ != AsyncState::Idle && async_state_ != AsyncState::Done && async_state_ != AsyncState::Failed) {
        return Status::invalid_argument("TableReader::prepare_index: request already in progress");
    }
    reset_async_();
    if (!valid_ || index_reader_ == nullptr) {
        return fail_async_(status_.is_ok() ? Status::corruption("TableReader: invalid table") : status_);
    }
    if (batch_reader_ == nullptr) { return fail_async_(Status::invalid_argument("TableReader: no batch reader")); }

    async_key_.assign(key.data(), key.size());
    Status s = index_reader_->prepare_lookup(async_key_);
    if (s.is_not_found()) {
        async_status_ = s;
        async_state_ = AsyncState::Done;
        return async_status_;
    }
    if (!s.is_ok()) { return fail_async_(s); }
    async_state_ = index_reader_->lookup_pending() ? AsyncState::IndexPending : AsyncState::IndexReady;
    return Status::ok();
}

Status TableReader::prepare_data() {
    if ((async_state_ == AsyncState::Done || async_state_ == AsyncState::Failed) && !async_status_.is_ok()) {
        return async_status_;
    }
    if (async_state_ != AsyncState::IndexPending && async_state_ != AsyncState::IndexReady) {
        return Status::invalid_argument("TableReader::prepare_data: index is not prepared");
    }
    if (async_state_ == AsyncState::IndexPending && !index_reader_->lookup_completed()) {
        return Status::invalid_argument("TableReader::prepare_data: index read not completed");
    }

    IndexBlockEntry entry;
    Status s = index_reader_->resolve_lookup(async_key_, &entry);
    if (s.is_not_found()) {
        async_status_ = s;
        async_state_ = AsyncState::Done;
        return async_status_;
    }
    if (!s.is_ok()) { return fail_async_(s); }
    entry.key = async_key_;
    async_entry_ = entry;

    if (async_entry_.is_tombstone()) {
        async_state_ = AsyncState::DataReady;
        return Status::ok();
    }
    if (data_reader_ == nullptr) { return fail_async_(Status::corruption("TableReader: invalid table")); }

    const DataBlockLocator locator{async_entry_.data_block_offset, async_entry_.data_block_size,
                                   async_entry_.data_slot_index};
    s = data_reader_->prepare_read(locator);
    if (!s.is_ok()) { return fail_async_(s); }
    async_state_ = data_reader_->read_pending() ? AsyncState::DataPending : AsyncState::DataReady;
    return Status::ok();
}

Status TableReader::finish_get(TableReaderEntry *out) {
    if (out == nullptr) { return Status::invalid_argument("TableReader::finish_get: null result"); }
    *out = TableReaderEntry();
    if ((async_state_ == AsyncState::Done || async_state_ == AsyncState::Failed) && !async_status_.is_ok()) {
        return async_status_;
    }
    if (async_state_ != AsyncState::DataPending && async_state_ != AsyncState::DataReady) {
        return Status::invalid_argument("TableReader::finish_get: data is not prepared");
    }
    if (async_state_ == AsyncState::DataPending && data_reader_ != nullptr && !data_reader_->read_completed()) {
        return Status::invalid_argument("TableReader::finish_get: data read not completed");
    }

    if (!async_entry_.is_tombstone()) {
        if (data_reader_ == nullptr) { return fail_async_(Status::corruption("TableReader: invalid table")); }
        std::string raw;
        Status s = data_reader_->resolve_read(async_key_, &raw);
        if (!s.is_ok()) { return fail_async_(s); }
        if (async_entry_.type == EntryType::Blob) {
            BlobHandle handle;
            if (!DataBlockReader::decode_blob(raw, &handle)) {
                return fail_async_(Status::corruption("TableReader: invalid blob handle"));
            }
            s = read_blob_(async_entry_, handle, &out->value);
            if (!s.is_ok()) { return fail_async_(s); }
        } else {
            out->value = std::move(raw);
        }
    }
    out->type = async_entry_.type;
    out->timestamp = async_entry_.timestamp;
    async_status_ = Status::ok();
    async_state_ = AsyncState::Done;
    return Status::ok();
}

Status TableReader::get(std::string_view key, TableReaderEntry *out) const {
    if (out == nullptr) { return Status::invalid_argument("TableReader::get: null result"); }
    *out = TableReaderEntry();
    if (!valid_ || index_reader_ == nullptr) {
        return status_.is_ok() ? Status::corruption("TableReader: invalid table") : status_;
    }

    IndexBlockEntry entry;
    Status s = index_reader_->lookup(key, &entry);
    if (!s.is_ok()) { return s; }

    out->type = entry.type;
    out->timestamp = entry.timestamp;
    return read_entry_value_(entry, &out->value);
}

class TableReaderIterator final : public Iterator {
  public:
    TableReaderIterator(const TableReader *reader, Comparator comparator) : reader_(reader), comparator_(comparator) {}

    ~TableReaderIterator() override { reset_block_(); }

    bool valid() const override { return valid_; }

    void seek_to_first() override {
        status_ = Status::ok();
        clear_current_();
        if (!reader_->valid_ || reader_->index_reader_ == nullptr || reader_->index_reader_->block_count() == 0) {
            return;
        }
        if (!load_block_(0)) { return; }
        slot_ = 0;
        load_current_();
    }

    void seek_to_last() override {
        status_ = Status::ok();
        clear_current_();
        if (!reader_->valid_ || reader_->index_reader_ == nullptr || reader_->index_reader_->block_count() == 0) {
            return;
        }
        if (!load_block_(reader_->index_reader_->block_count() - 1)) { return; }
        slot_ = index_reader_->size() - 1;
        load_current_();
    }

    void seek(std::string_view target) override {
        status_ = Status::ok();
        clear_current_();
        if (!reader_->valid_ || reader_->index_reader_ == nullptr || reader_->index_reader_->block_count() == 0) {
            return;
        }

        const size_t block_index = reader_->index_reader_->summary_lower_bound(target);
        if (block_index >= reader_->index_reader_->block_count()) { return; }
        if (!load_block_(block_index)) { return; }

        const size_t slot = index_reader_->lower_bound(target, comparator_);
        if (slot >= index_reader_->size()) { return; }
        slot_ = slot;
        load_current_();
    }

    void next() override {
        assert(valid_);
        status_ = Status::ok();
        if (slot_ + 1 < index_reader_->size()) {
            ++slot_;
            load_current_();
            return;
        }
        if (block_index_ + 1 >= reader_->index_reader_->block_count()) {
            clear_current_();
            return;
        }
        if (!load_block_(block_index_ + 1)) { return; }
        slot_ = 0;
        load_current_();
    }

    void prev() override {
        assert(valid_);
        status_ = Status::ok();
        if (slot_ > 0) {
            --slot_;
            load_current_();
            return;
        }
        if (block_index_ == 0) {
            clear_current_();
            return;
        }
        if (!load_block_(block_index_ - 1)) { return; }
        slot_ = index_reader_->size() - 1;
        load_current_();
    }

    std::string_view key() const override {
        assert(valid_);
        return key_;
    }

    std::string_view value() const override {
        assert(valid_);
        if (!value_loaded_) {
            std::string raw_value;
            Status s = reader_->read_entry_value_(current_, &raw_value);
            value_.clear();
            if (!s.is_ok()) {
                status_ = s;
                value_loaded_ = true;
                valid_ = false;
                return {};
            }
            value_.reserve(sizeof(uint8_t) + sizeof(uint64_t) + raw_value.size());
            value_.push_back(static_cast<char>(static_cast<uint8_t>(current_.type)));
            put_fixed_64(&value_, current_.timestamp);
            value_.append(raw_value.data(), raw_value.size());
            value_loaded_ = true;
        }
        return value_;
    }

    Status status() const override { return status_; }

  private:
    void clear_current_() {
        valid_ = false;
        value_loaded_ = false;
        key_.clear();
        value_.clear();
        current_ = IndexBlockEntry();
    }

    void reset_block_() {
        delete index_reader_;
        index_reader_ = nullptr;
        index_pin_ = BlockCache::Handle();
        index_scratch_.clear();
    }

    bool load_block_(size_t block_index) {
        reset_block_();
        if (reader_->index_reader_ == nullptr || block_index >= reader_->index_reader_->block_count()) { return false; }

        std::string_view body;
        Status s = reader_->index_reader_->read_block(block_index, &index_pin_, &index_scratch_, &body);
        if (!s.is_ok()) {
            status_ = s;
            return false;
        }

        index_reader_ = new IndexBlockReader(body);
        if (!index_reader_->valid()) {
            status_ = Status::corruption("TableReaderIterator: invalid index block", std::to_string(block_index));
            reset_block_();
            return false;
        }
        if (index_reader_->empty()) {
            status_ = Status::corruption("TableReaderIterator: empty index block", std::to_string(block_index));
            reset_block_();
            return false;
        }
        block_index_ = block_index;
        return true;
    }

    void load_current_() {
        valid_ = false;
        value_loaded_ = false;
        value_.clear();
        if (index_reader_ == nullptr || slot_ >= index_reader_->size()) { return; }

        const IndexBlockEntry entry = index_reader_->entry(slot_);
        key_.assign(entry.key.data(), entry.key.size());
        current_ = entry;
        current_.key = key_;
        valid_ = true;
    }

    const TableReader *reader_;
    Comparator comparator_;
    size_t block_index_ = 0;
    size_t slot_ = 0;
    mutable bool valid_ = false;

    BlockCache::Handle index_pin_;
    std::string index_scratch_;
    IndexBlockReader *index_reader_ = nullptr;

    std::string key_;
    IndexBlockEntry current_;
    mutable std::string value_;
    mutable bool value_loaded_ = false;
    mutable Status status_;
};

Iterator *TableReader::new_iterator(Comparator comparator) const {
    if (!valid_) {
        return new_error_iterator(status_.is_ok() ? Status::corruption("TableReader: invalid table") : status_);
    }
    if (index_reader_ == nullptr || index_reader_->block_count() == 0) { return new_empty_iterator(); }
    if (comparator.compare == nullptr) { comparator = comparator_; }
    return new TableReaderIterator(this, comparator);
}

} // namespace ANCHORDB_NAMESPACE
