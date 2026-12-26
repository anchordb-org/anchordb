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

#include "index_reader.h"
#include "anchordb/anchordb_namespace.h"
#include "anchordb/status.h"
#include "sstable/index_block.h"
#include "sstable/index_writer.h"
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
    if (view.size() < n) { return Status::corruption("IndexReader: short read", std::to_string(view.size())); }
    if (view.data() != buf->data()) { std::memmove(buf->data(), view.data(), n); }
    *out = std::string_view(buf->data(), n);
    return Status::ok();
}

} // namespace

IndexReader::IndexReader(Env *env, const std::string &filename, const Comparator &comparator,
                         CompressorRegistry *compressor_registry, const Filter &filter, BlockCache *block_cache,
                         uint64_t table_id, BatchReader *batch_reader)
    : comparator_(comparator), compressor_registry_(compressor_registry), block_cache_(block_cache),
      table_id_(table_id), batch_reader_(batch_reader) {
    if (comparator_.compare == nullptr) { comparator_ = new_byte_wise_comparator(); }
    if (env == nullptr) {
        status_ = Status::invalid_argument("IndexReader: null env");
        return;
    }

    uint64_t file_size = 0;
    status_ = env->get_file_size(filename, &file_size);
    if (!status_.is_ok()) { return; }
    if (file_size < kIndexFooterSize) {
        status_ = Status::corruption("IndexReader: file too small");
        return;
    }

    status_ = env->new_rand_file(filename, &index_file_);
    if (!status_.is_ok()) { return; }

    std::string footer_buf;
    std::string_view footer;
    status_ = read_exact(index_file_, file_size - kIndexFooterSize, kIndexFooterSize, &footer_buf, &footer);
    if (!status_.is_ok()) { return; }

    const uint32_t stored_crc = decode_fixed_32(footer.data() + kIndexFooterSize - sizeof(uint32_t));
    if (mask(value(footer.data(), kIndexFooterSize - sizeof(uint32_t))) != stored_crc) {
        status_ = Status::corruption("IndexReader: footer crc mismatch");
        return;
    }

    if (std::memcmp(footer.data(), kIndexMagic, sizeof(kIndexMagic)) != 0) {
        status_ = Status::corruption("IndexReader: footer magic mismatch");
        return;
    }

    const char *ptr = footer.data() + sizeof(kIndexMagic);
    const auto version = static_cast<uint8_t>(*ptr++);
    if (version != kIndexFormatVersion) {
        status_ = Status::corruption("IndexReader: footer version mismatch");
        return;
    }
    compressor_id_ = static_cast<CompressorType>(static_cast<uint8_t>(*ptr++));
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
    const uint64_t data_end = file_size - kIndexFooterSize;
    if (summary_offset > data_end || summary_size > data_end - summary_offset) {
        status_ = Status::corruption("IndexReader: summary out of range");
        return;
    }
    if (filter_offset > data_end || filter_size > data_end - filter_offset) {
        status_ = Status::corruption("IndexReader: filter out of range");
        return;
    }
    if (filter_offset != summary_offset + summary_size || filter_offset + filter_size != data_end) {
        status_ = Status::corruption("IndexReader: metadata regions are not contiguous");
        return;
    }
    if (summary_size > std::numeric_limits<size_t>::max() || filter_size > std::numeric_limits<size_t>::max()) {
        status_ = Status::corruption("IndexReader: metadata region too large");
        return;
    }

    std::string_view summary_view;
    status_ =
        read_exact(index_file_, summary_offset, static_cast<size_t>(summary_size), &summary_buffer_, &summary_view);
    if (!status_.is_ok()) { return; }

    summary_ = new SummaryReader(summary_buffer_, comparator_);
    if (!summary_->valid()) {
        status_ = Status::corruption("IndexReader: invalid summary");
        return;
    }
    if (summary_->size() != block_count) {
        status_ = Status::corruption("IndexReader: summary block count mismatch");
        return;
    }

    for (size_t i = 0; i < summary_->size(); ++i) {
        const SummaryEntry entry = summary_->entry(i);
        if (entry.stored_size == 0 || entry.block_offset > summary_offset ||
            entry.stored_size > summary_offset - entry.block_offset) {
            status_ = Status::corruption("IndexReader: summary entry out of range", std::to_string(entry.block_offset));
            return;
        }
    }

    if (filter_id_ != FilterType::None) {
        std::string_view filter_view;
        status_ =
            read_exact(index_file_, filter_offset, static_cast<size_t>(filter_size), &filter_buffer_, &filter_view);
        if (!status_.is_ok()) { return; }

        FilterReader *parsed = new FilterReader(filter, filter_buffer_, static_cast<uint8_t>(filter_id_), key_count);
        if (parsed->valid()) {
            filter_ = parsed;
        } else {
            delete parsed;
        }
    }

    valid_ = true;
    status_ = Status::ok();
}

IndexReader::~IndexReader() {
    abort_lookup();
    delete summary_;
    delete filter_;
    delete index_file_;
}

void IndexReader::abort_lookup() {
    if (lookup_state_ == LookupState::Pending && batch_reader_ != nullptr) { (void)batch_reader_->wait(); }
    reset_lookup_();
}

bool IndexReader::lookup_completed() const { return lookup_state_ != LookupState::Pending || lookup_done_; }

Status IndexReader::decode_block_(std::string_view stored, std::string *plain) const {
    if (stored.size() < kIndexBlockHeaderSize) {
        return Status::corruption("IndexReader: truncated index block header");
    }

    const auto block_compressor_id = static_cast<uint8_t>(stored[0]);
    stored.remove_prefix(kIndexBlockHeaderSize);

    if (block_compressor_id == static_cast<uint8_t>(CompressorType::None)) {
        plain->assign(stored.data(), stored.size());
        return Status::ok();
    }

    Compressor codec;
    if (compressor_registry_ != nullptr) { codec = compressor_registry_->find(block_compressor_id); }
    if (codec.id != block_compressor_id || codec.uncompress == nullptr || codec.get_uncompressed_length == nullptr) {
        return Status::corruption("IndexReader: compressor unavailable", std::to_string(block_compressor_id));
    }

    size_t uncompressed_size = 0;
    if (!codec.get_uncompressed_length(stored.data(), stored.size(), &uncompressed_size)) {
        return Status::corruption("IndexReader: bad compressed index block length");
    }
    plain->resize(uncompressed_size);
    if (uncompressed_size != 0 && !codec.uncompress(stored.data(), stored.size(), plain->data())) {
        return Status::corruption("IndexReader: index block decompression failed");
    }
    return Status::ok();
}

bool IndexReader::cache_lookup_(uint64_t offset, BlockCache::Handle *handle) const {
    if (block_cache_ == nullptr) { return false; }
    const BlockCacheKey key{offset, table_id_, BlockType::Index};
    return block_cache_->get(key, handle).is_ok();
}

void IndexReader::cache_store_(uint64_t offset, std::string_view block) const {
    if (block_cache_ == nullptr) { return; }
    const BlockCacheKey key{offset, table_id_, BlockType::Index};
    (void)block_cache_->put(key, block);
}

void IndexReader::reset_lookup_() {
    lookup_state_ = LookupState::Idle;
    lookup_offset_ = 0;
    lookup_size_ = 0;
    lookup_raw_.clear();
    lookup_plain_.clear();
    lookup_op_status_ = Status::ok();
    lookup_bytes_read_ = 0;
    lookup_done_ = false;
    lookup_pin_ = BlockCache::Handle();
}

size_t IndexReader::summary_lower_bound(std::string_view key) const {
    if (!valid_ || summary_ == nullptr || summary_->empty()) { return 0; }
    return summary_->lower_bound(key);
}

SummaryEntry IndexReader::summary_entry(size_t block_index) const {
    if (!valid_ || summary_ == nullptr || block_index >= summary_->size()) { return SummaryEntry(); }
    return summary_->entry(block_index);
}

Status IndexReader::read_block(size_t block_index, BlockCache::Handle *pin, std::string *scratch,
                               std::string_view *out) const {
    *out = std::string_view();
    if (!valid_ || summary_ == nullptr || block_index >= summary_->size()) {
        return Status::invalid_argument("IndexReader: block index out of range");
    }
    if (pin == nullptr || scratch == nullptr) { return Status::invalid_argument("IndexReader: null block output"); }
    *pin = BlockCache::Handle();

    const SummaryEntry entry = summary_->entry(block_index);
    if (cache_lookup_(entry.block_offset, pin)) {
        *out = pin->value();
        return Status::ok();
    }
    if (entry.stored_size > std::numeric_limits<size_t>::max()) {
        return Status::corruption("IndexReader: index block too large");
    }

    std::string stored_buf;
    std::string_view stored;
    Status s =
        read_exact(index_file_, entry.block_offset, static_cast<size_t>(entry.stored_size), &stored_buf, &stored);
    if (!s.is_ok()) { return s; }
    s = decode_block_(stored, scratch);
    if (!s.is_ok()) { return s; }

    cache_store_(entry.block_offset, *scratch);
    *out = std::string_view(scratch->data(), scratch->size());
    return Status::ok();
}

Status IndexReader::lookup(std::string_view key, IndexBlockEntry *entry) const {
    if (entry == nullptr) { return Status::invalid_argument("IndexReader::lookup: null result"); }
    *entry = IndexBlockEntry();
    if (!valid_) { return status_.is_ok() ? Status::corruption("IndexReader: invalid index") : status_; }
    if (!key_may_match(key) || summary_ == nullptr || summary_->empty()) {
        return Status::not_found("IndexReader: key not found");
    }

    const size_t block_index = summary_->lower_bound(key);
    if (block_index >= summary_->size()) { return Status::not_found("IndexReader: key not found"); }

    BlockCache::Handle pin;
    std::string scratch;
    std::string_view body;
    Status s = read_block(block_index, &pin, &scratch, &body);
    if (!s.is_ok()) { return s; }

    IndexBlockReader block(body);
    if (!block.valid()) { return Status::corruption("IndexReader: invalid index block"); }
    const size_t slot = block.lower_bound(key, comparator_);
    if (slot >= block.size()) { return Status::not_found("IndexReader: key not found"); }

    IndexBlockEntry found = block.entry(slot);
    if (comparator_.compare(found.key, key) != 0) { return Status::not_found("IndexReader: key not found"); }
    found.key = key;
    *entry = found;
    return Status::ok();
}

Status IndexReader::prepare_lookup(std::string_view key) {
    if (lookup_state_ != LookupState::Idle) {
        return Status::invalid_argument("IndexReader: lookup already in progress");
    }
    reset_lookup_();
    if (!valid_) { return status_.is_ok() ? Status::corruption("IndexReader: invalid index") : status_; }
    if (batch_reader_ == nullptr) { return Status::invalid_argument("IndexReader: no batch reader"); }
    if (!key_may_match(key) || summary_ == nullptr || summary_->empty()) {
        return Status::not_found("IndexReader: key not found");
    }

    const size_t block_index = summary_->lower_bound(key);
    if (block_index >= summary_->size()) { return Status::not_found("IndexReader: key not found"); }

    const SummaryEntry entry = summary_->entry(block_index);
    lookup_offset_ = entry.block_offset;
    lookup_size_ = entry.stored_size;
    if (cache_lookup_(entry.block_offset, &lookup_pin_)) {
        lookup_state_ = LookupState::Ready;
        return Status::ok();
    }
    if (entry.stored_size > std::numeric_limits<size_t>::max()) {
        return Status::corruption("IndexReader: index block too large");
    }

    lookup_raw_.resize(static_cast<size_t>(entry.stored_size));
    ReadOp op;
    op.file = index_file_->handle();
    op.offset = entry.block_offset;
    op.size = lookup_raw_.size();
    op.dst = lookup_raw_.data();
    op.status = &lookup_op_status_;
    op.bytes_read = &lookup_bytes_read_;
    op.done = &lookup_done_;
    if (!batch_reader_->add(op)) {
        reset_lookup_();
        return Status::invalid_argument("IndexReader: batch reader busy");
    }
    lookup_state_ = LookupState::Pending;
    return Status::ok();
}

Status IndexReader::resolve_lookup(std::string_view key, IndexBlockEntry *entry) {
    if (entry == nullptr) { return Status::invalid_argument("IndexReader::resolve_lookup: null result"); }
    *entry = IndexBlockEntry();
    if (lookup_state_ != LookupState::Ready && lookup_state_ != LookupState::Pending) {
        return Status::invalid_argument("IndexReader: no lookup prepared");
    }

    std::string_view body;
    if (lookup_state_ == LookupState::Pending) {
        if (!lookup_done_) { return Status::invalid_argument("IndexReader: index read not completed"); }
        if (!lookup_op_status_.is_ok()) {
            const Status s = lookup_op_status_;
            reset_lookup_();
            return s;
        }
        if (lookup_bytes_read_ != lookup_raw_.size()) {
            const Status s = Status::corruption("IndexReader: short read", std::to_string(lookup_bytes_read_));
            reset_lookup_();
            return s;
        }
        Status s = decode_block_(lookup_raw_, &lookup_plain_);
        if (!s.is_ok()) {
            reset_lookup_();
            return s;
        }
        cache_store_(lookup_offset_, lookup_plain_);
        body = lookup_plain_;
    } else {
        body = lookup_pin_.value();
    }

    IndexBlockReader block(body);
    if (!block.valid()) {
        reset_lookup_();
        return Status::corruption("IndexReader: invalid index block");
    }
    const size_t slot = block.lower_bound(key, comparator_);
    if (slot >= block.size()) {
        reset_lookup_();
        return Status::not_found("IndexReader: key not found");
    }
    IndexBlockEntry found = block.entry(slot);
    if (comparator_.compare(found.key, key) != 0) {
        reset_lookup_();
        return Status::not_found("IndexReader: key not found");
    }
    found.key = key;
    *entry = found;
    reset_lookup_();
    return Status::ok();
}

class IndexReaderIterator : public Iterator {
  public:
    IndexReaderIterator(const IndexReader *reader, Comparator comparator) : reader_(reader), comparator_(comparator) {}
    ~IndexReaderIterator() override { invalidate_(); }

    bool valid() const override { return block_iter_ != nullptr && block_iter_->valid(); }

    void seek_to_first() override {
        status_ = Status::ok();
        invalidate_();
        if (reader_->block_count() == 0) { return; }
        if (!load_block_(0)) { return; }
        block_iter_->seek_to_first();
    }

    void seek_to_last() override {
        status_ = Status::ok();
        invalidate_();
        if (reader_->block_count() == 0) { return; }
        if (!load_block_(reader_->block_count() - 1)) { return; }
        block_iter_->seek_to_last();
    }

    void seek(std::string_view target) override {
        status_ = Status::ok();
        invalidate_();
        const size_t block_index = reader_->summary_->lower_bound(target);
        if (block_index >= reader_->block_count()) { return; }
        if (!load_block_(block_index)) { return; }
        block_iter_->seek(target);
    }

    void next() override {
        assert(valid());
        status_ = Status::ok();
        block_iter_->next();
        if (block_iter_->valid()) { return; }

        const size_t next_block = block_index_ + 1;
        if (next_block >= reader_->block_count()) {
            invalidate_();
            return;
        }
        if (!load_block_(next_block)) { return; }
        block_iter_->seek_to_first();
    }

    void prev() override {
        assert(valid());
        status_ = Status::ok();
        block_iter_->prev();
        if (block_iter_->valid()) { return; }

        if (block_index_ == 0) {
            invalidate_();
            return;
        }
        if (!load_block_(block_index_ - 1)) { return; }
        block_iter_->seek_to_last();
    }

    std::string_view key() const override {
        assert(valid());
        return block_iter_->key();
    }

    std::string_view value() const override {
        assert(valid());
        return block_iter_->value();
    }

    Status status() const override { return status_; }

  private:
    void invalidate_() {
        delete block_iter_;
        block_iter_ = nullptr;
        delete block_reader_;
        block_reader_ = nullptr;
        pin_ = BlockCache::Handle();
    }

    bool load_block_(size_t block_index) {
        invalidate_();
        std::string_view block;
        status_ = reader_->read_block(block_index, &pin_, &plain_buf_, &block);
        if (!status_.is_ok()) { return false; }

        block_reader_ = new IndexBlockReader(block);
        if (!block_reader_->valid()) {
            status_ = Status::corruption("IndexReader: invalid index block", std::to_string(block_index));
            invalidate_();
            return false;
        }

        block_index_ = block_index;
        block_iter_ = block_reader_->new_iterator(comparator_);
        return true;
    }

    const IndexReader *reader_;
    Comparator comparator_;
    size_t block_index_ = 0;
    std::string plain_buf_;
    BlockCache::Handle pin_;
    IndexBlockReader *block_reader_ = nullptr;
    Iterator *block_iter_ = nullptr;
    Status status_;
};

Iterator *IndexReader::new_iterator(Comparator comparator) const {
    if (!valid_) { return new_error_iterator(status_); }
    if (summary_ == nullptr || summary_->empty()) { return new_empty_iterator(); }
    if (comparator.compare == nullptr) { comparator = comparator_; }
    return new IndexReaderIterator(this, comparator);
}

} // namespace ANCHORDB_NAMESPACE
