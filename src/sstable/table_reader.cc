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
#include "anchordb/compressor.h"
#include "anchordb/status.h"
#include "file/filename.h"
#include "sstable/data_block.h"
#include "sstable/data_writer.h"
#include "sstable/index_block.h"
#include "sstable/index_writer.h"
#include "sstable/vlog.h"
#include "table_reader.h"
#include "util/coding.h"
#include "util/compressor_registry.h"
#include "util/crc32.h"
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

namespace ANCHORDB_NAMESPACE {

namespace {

Status read_exact(RandFile *file, uint64_t offset, size_t n, std::string *buf, std::string_view *out) {
    *out = std::string_view();
    if (n == 0) {
        buf->clear();
        return Status::ok();
    }

    buf->resize(n);
    std::string_view view;
    Status s = file->read(offset, n, &view, buf->data());
    if (!s.is_ok()) { return s; }
    if (view.size() < n) { return Status::corruption("TableReader: short read", std::to_string(view.size())); }
    if (view.data() != buf->data()) { std::memmove(buf->data(), view.data(), n); }
    *out = std::string_view(buf->data(), n);
    return Status::ok();
}

} // namespace

TableReader::TableReader(Env *env, const std::string &data_filename, const std::string &index_filename,
                         uint64_t table_id, BlockCache *block_cache, VlogReaderCache *vlog_cache,
                         const Comparator &comparator, CompressorRegistry *compressor_registry, const Filter &filter)
    : env_(env), data_filename_(data_filename), index_filename_(index_filename), table_id_(table_id),
      block_cache_(block_cache), vlog_cache_(vlog_cache), comparator_(comparator),
      compressor_registry_(compressor_registry), filter_spec_(filter) {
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
    if (data_filename_.empty() || index_filename_.empty()) {
        status_ = Status::invalid_argument("TableReader: missing data or index file name");
        return;
    }

    status_ = env_->get_file_size(data_filename_, &data_file_size_);
    if (!status_.is_ok()) { return; }
    status_ = env_->get_file_size(index_filename_, &index_file_size_);
    if (!status_.is_ok()) { return; }
    if (data_file_size_ < kDataFileHeaderSize) {
        status_ = Status::corruption("TableReader: data file too small");
        return;
    }
    if (index_file_size_ < kIndexFooterSize) {
        status_ = Status::corruption("TableReader: index file too small");
        return;
    }

    status_ = env_->new_rand_file(data_filename_, &data_file_);
    if (!status_.is_ok()) { return; }
    status_ = env_->new_rand_file(index_filename_, &index_file_);
    if (!status_.is_ok()) { return; }

    std::string header_buf;
    std::string_view header;
    status_ = read_exact(data_file_, 0, kDataFileHeaderSize, &header_buf, &header);
    if (!status_.is_ok()) { return; }
    status_ = validate_data_file_header(header);
    if (!status_.is_ok()) { return; }

    std::string footer_buf;
    std::string_view footer;
    status_ = read_exact(index_file_, index_file_size_ - kIndexFooterSize, kIndexFooterSize, &footer_buf, &footer);
    if (!status_.is_ok()) { return; }

    const uint32_t stored_crc = decode_fixed_32(footer.data() + kIndexFooterSize - sizeof(uint32_t));
    if (mask(value(footer.data(), kIndexFooterSize - sizeof(uint32_t))) != stored_crc) {
        status_ = Status::corruption("TableReader: footer crc mismatch");
        return;
    }
    if (std::memcmp(footer.data(), kIndexMagic, sizeof(kIndexMagic)) != 0) {
        status_ = Status::corruption("TableReader: footer magic mismatch");
        return;
    }

    const char *ptr = footer.data() + sizeof(kIndexMagic);
    const auto version = static_cast<uint8_t>(*ptr++);
    if (version != kIndexFormatVersion) {
        status_ = Status::corruption("TableReader: footer version mismatch");
        return;
    }
    index_compressor_id_ = static_cast<CompressorType>(static_cast<uint8_t>(*ptr++));
    filter_id_ = static_cast<FilterType>(static_cast<uint8_t>(*ptr++));
    ++ptr;

    const uint64_t summary_offset = read_fixed_64(ptr);
    const uint64_t summary_size = read_fixed_64(ptr);
    const uint64_t filter_offset = read_fixed_64(ptr);
    const uint64_t filter_size = read_fixed_64(ptr);
    const uint32_t block_count = read_fixed_32(ptr);
    const uint32_t key_count = read_fixed_32(ptr);
    (void)read_fixed_32(ptr);

    // Codec availability is checked per block from the block header; the
    // footer id only records the configured codec and blocks may have fallen
    // back to uncompressed storage.
    const uint64_t data_end = index_file_size_ - kIndexFooterSize;
    if (summary_offset > data_end || summary_size > data_end - summary_offset) {
        status_ = Status::corruption("TableReader: summary out of range");
        return;
    }
    if (filter_offset > data_end || filter_size > data_end - filter_offset) {
        status_ = Status::corruption("TableReader: filter out of range");
        return;
    }
    if (filter_offset != summary_offset + summary_size || filter_offset + filter_size != data_end) {
        status_ = Status::corruption("TableReader: metadata regions are not contiguous");
        return;
    }
    if (summary_size > std::numeric_limits<size_t>::max() || filter_size > std::numeric_limits<size_t>::max()) {
        status_ = Status::corruption("TableReader: metadata region too large");
        return;
    }

    std::string_view summary_view;
    status_ =
        read_exact(index_file_, summary_offset, static_cast<size_t>(summary_size), &summary_buffer_, &summary_view);
    if (!status_.is_ok()) { return; }

    summary_ = new SummaryReader(summary_buffer_, comparator_);
    if (!summary_->valid()) {
        status_ = Status::corruption("TableReader: invalid summary");
        return;
    }
    if (summary_->size() != block_count) {
        status_ = Status::corruption("TableReader: summary block count mismatch");
        return;
    }
    for (size_t i = 0; i < summary_->size(); ++i) {
        const SummaryEntry entry = summary_->entry(i);
        if (entry.stored_size == 0 || entry.block_offset > summary_offset ||
            entry.stored_size > summary_offset - entry.block_offset) {
            status_ = Status::corruption("TableReader: summary entry out of range", std::to_string(entry.block_offset));
            return;
        }
    }

    if (filter_id_ != FilterType::None) {
        std::string_view filter_view;
        status_ =
            read_exact(index_file_, filter_offset, static_cast<size_t>(filter_size), &filter_buffer_, &filter_view);
        if (!status_.is_ok()) { return; }

        FilterReader *parsed =
            new FilterReader(filter_spec_, filter_buffer_, static_cast<uint8_t>(filter_id_), key_count);
        if (parsed->valid()) {
            filter_ = parsed;
        } else {
            delete parsed;
        }
    }

    valid_ = true;
    status_ = Status::ok();
}

TableReader::~TableReader() {
    delete filter_;
    delete summary_;
    delete data_file_;
    delete index_file_;
}

bool TableReader::cache_lookup_(uint64_t offset, BlockType type, BlockCache::Handle *handle) const {
    const BlockCacheKey key{offset, table_id_, type};
    return block_cache_->get(key, handle).is_ok();
}

void TableReader::cache_store_(uint64_t offset, BlockType type, std::string_view block) const {
    const BlockCacheKey key{offset, table_id_, type};
    (void)block_cache_->put(key, block);
}

Status TableReader::read_index_block_(uint64_t block_offset, uint64_t stored_size, BlockCache::Handle *pin,
                                      std::string *scratch, std::string_view *out) const {
    *out = std::string_view();
    if (cache_lookup_(block_offset, BlockType::Index, pin)) {
        *out = pin->value();
        return Status::ok();
    }
    if (stored_size > std::numeric_limits<size_t>::max()) {
        return Status::corruption("TableReader: index block too large");
    }

    std::string stored_buf;
    std::string_view stored;
    Status s = read_exact(index_file_, block_offset, static_cast<size_t>(stored_size), &stored_buf, &stored);
    if (!s.is_ok()) { return s; }
    if (stored.size() < kIndexBlockHeaderSize) {
        return Status::corruption("TableReader: truncated index block header");
    }

    const auto block_compressor_id = static_cast<uint8_t>(stored[0]);
    stored.remove_prefix(kIndexBlockHeaderSize);

    if (block_compressor_id == static_cast<uint8_t>(CompressorType::None)) {
        scratch->assign(stored.data(), stored.size());
    } else {
        Compressor codec;
        if (compressor_registry_ != nullptr) { codec = compressor_registry_->find(block_compressor_id); }
        if (codec.id != block_compressor_id || codec.uncompress == nullptr ||
            codec.get_uncompressed_length == nullptr) {
            return Status::corruption("TableReader: index compressor unavailable", std::to_string(block_compressor_id));
        }
        size_t uncompressed_size = 0;
        if (!codec.get_uncompressed_length(stored.data(), stored.size(), &uncompressed_size)) {
            return Status::corruption("TableReader: bad compressed index block length");
        }
        scratch->resize(uncompressed_size);
        if (uncompressed_size != 0 && !codec.uncompress(stored.data(), stored.size(), scratch->data())) {
            return Status::corruption("TableReader: index block decompression failed");
        }
    }

    cache_store_(block_offset, BlockType::Index, *scratch);
    *out = std::string_view(scratch->data(), scratch->size());
    return Status::ok();
}

Status TableReader::read_data_block_(const IndexBlockEntry &entry, BlockCache::Handle *pin, std::string *scratch,
                                     std::string_view *out) const {
    *out = std::string_view();
    if (cache_lookup_(entry.data_block_offset, BlockType::Data, pin)) {
        *out = pin->value();
        return Status::ok();
    }
    if (entry.data_block_size < kDataBlockHeaderSize || entry.data_block_size > std::numeric_limits<size_t>::max()) {
        return Status::corruption("TableReader: invalid data block size");
    }
    if (entry.data_block_offset > data_file_size_ ||
        entry.data_block_size > data_file_size_ - entry.data_block_offset) {
        return Status::corruption("TableReader: data block out of range");
    }

    std::string frame_buf;
    std::string_view frame;
    Status s =
        read_exact(data_file_, entry.data_block_offset, static_cast<size_t>(entry.data_block_size), &frame_buf, &frame);
    if (!s.is_ok()) { return s; }

    const uint8_t codec_id = static_cast<uint8_t>(frame[0]);
    const uint64_t uncompressed_size = decode_fixed_64(frame.data() + 4);
    const uint64_t stored_body_size = decode_fixed_64(frame.data() + 12);
    if (stored_body_size != frame.size() - kDataBlockHeaderSize) {
        return Status::corruption("TableReader: data block length mismatch");
    }
    if (uncompressed_size > kMaxDataBlockSize) { return Status::corruption("TableReader: data block too large"); }

    const char *stored = frame.data() + kDataBlockHeaderSize;
    const size_t stored_size = static_cast<size_t>(stored_body_size);
    if (codec_id == 0) {
        if (stored_body_size != uncompressed_size) {
            return Status::corruption("TableReader: data block length mismatch");
        }
        scratch->assign(stored, stored_size);
    } else {
        Compressor codec;
        if (compressor_registry_ != nullptr) { codec = compressor_registry_->find(codec_id); }
        if (codec.id != codec_id || codec.uncompress == nullptr || codec.get_uncompressed_length == nullptr) {
            return Status::corruption("TableReader: data compressor unavailable", std::to_string(codec_id));
        }
        size_t reported_size = 0;
        if (!codec.get_uncompressed_length(stored, stored_size, &reported_size)) {
            return Status::corruption("TableReader: bad compressed data block");
        }
        if (reported_size != uncompressed_size) {
            return Status::corruption("TableReader: data block length mismatch");
        }
        scratch->resize(static_cast<size_t>(uncompressed_size));
        if (uncompressed_size != 0 && !codec.uncompress(stored, stored_size, scratch->data())) {
            return Status::corruption("TableReader: data block decompression failed");
        }
    }

    cache_store_(entry.data_block_offset, BlockType::Data, *scratch);
    *out = std::string_view(scratch->data(), scratch->size());
    return Status::ok();
}

Status TableReader::read_entry_value_(const IndexBlockEntry &entry, std::string *value) const {
    value->clear();
    if (entry.type == EntryType::Tombstone) { return Status::ok(); }

    BlockCache::Handle pin;
    std::string scratch;
    std::string_view body;
    Status s = read_data_block_(entry, &pin, &scratch, &body);
    if (!s.is_ok()) { return s; }

    DataBlockReader block(body);
    if (!block.valid()) { return Status::corruption("TableReader: invalid data block"); }
    if (entry.data_slot_index >= block.size()) {
        return Status::corruption("TableReader: data slot out of range", std::to_string(entry.data_slot_index));
    }
    const DataBlockEntry record = block.entry(entry.data_slot_index);
    if (record.key != entry.key) { return Status::corruption("TableReader: data record key mismatch"); }
    if (entry.type == EntryType::Blob) {
        BlobHandle handle;
        if (!DataBlockReader::decode_blob(record.value, &handle)) {
            return Status::corruption("TableReader: invalid blob handle");
        }
        return read_blob_(entry, handle, value);
    }

    value->assign(record.value.data(), record.value.size());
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

Status TableReader::get(std::string_view key, TableReaderEntry *out) const {
    if (out == nullptr) { return Status::invalid_argument("TableReader::get: null result"); }
    *out = TableReaderEntry();
    if (!valid_) { return status_.is_ok() ? Status::corruption("TableReader: invalid table") : status_; }
    if (!key_may_match(key)) { return Status::not_found("TableReader: key not found"); }

    const size_t block_index = summary_->lower_bound(key);
    if (block_index >= summary_->size()) { return Status::not_found("TableReader: key not found"); }

    const SummaryEntry summary_entry = summary_->entry(block_index);
    BlockCache::Handle pin;
    std::string scratch;
    std::string_view body;
    Status s = read_index_block_(summary_entry.block_offset, summary_entry.stored_size, &pin, &scratch, &body);
    if (!s.is_ok()) { return s; }

    IndexBlockReader index_block(body);
    if (!index_block.valid()) { return Status::corruption("TableReader: invalid index block"); }
    const size_t slot = index_block.lower_bound(key, comparator_);
    if (slot >= index_block.size()) { return Status::not_found("TableReader: key not found"); }

    const IndexBlockEntry entry = index_block.entry(slot);
    if (comparator_.compare(entry.key, key) != 0) { return Status::not_found("TableReader: key not found"); }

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
        if (!reader_->valid_ || reader_->summary_ == nullptr || reader_->summary_->empty()) { return; }
        if (!load_block_(0)) { return; }
        slot_ = 0;
        load_current_();
    }

    void seek_to_last() override {
        status_ = Status::ok();
        clear_current_();
        if (!reader_->valid_ || reader_->summary_ == nullptr || reader_->summary_->empty()) { return; }
        if (!load_block_(reader_->summary_->size() - 1)) { return; }
        slot_ = index_reader_->size() - 1;
        load_current_();
    }

    void seek(std::string_view target) override {
        status_ = Status::ok();
        clear_current_();
        if (!reader_->valid_ || reader_->summary_ == nullptr || reader_->summary_->empty()) { return; }

        const size_t block_index = reader_->summary_->lower_bound(target);
        if (block_index >= reader_->summary_->size()) { return; }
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
        if (block_index_ + 1 >= reader_->summary_->size()) {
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
        if (block_index >= reader_->summary_->size()) { return false; }

        const SummaryEntry entry = reader_->summary_->entry(block_index);
        std::string_view body;
        Status s =
            reader_->read_index_block_(entry.block_offset, entry.stored_size, &index_pin_, &index_scratch_, &body);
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
    if (summary_ == nullptr || summary_->empty()) { return new_empty_iterator(); }
    if (comparator.compare == nullptr) { comparator = comparator_; }
    return new TableReaderIterator(this, comparator);
}

} // namespace ANCHORDB_NAMESPACE
