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
#include "index_block.h"
#include "sstable/data_writer.h"
#include "sstable/index_writer.h"
#include "util/coding.h"
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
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
                         const Compressor &compressor, const Filter &filter)
    : comparator_(comparator), compressor_(compressor) {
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

    if (std::memcmp(footer.data(), kIndexMagic, sizeof(kIndexMagic)) != 0) {
        status_ = Status::corruption("IndexReader: footer magic mismatch");
        return;
    }

    const char *ptr = footer.data() + sizeof(kIndexMagic);
    if (decode_fixed_32(ptr) != kIndexFormatVersion) {
        status_ = Status::corruption("IndexReader: footer version mismatch");
        return;
    }

    const uint64_t summary_offset = decode_fixed_64(ptr);
    const uint32_t summary_size = decode_fixed_32(ptr);
    const uint64_t filter_offset = decode_fixed_64(ptr);
    const uint32_t filter_size = decode_fixed_32(ptr);
    compressor_id_ = decode_fixed_32(ptr);
    block_size_ = decode_fixed_32(ptr);
    const uint32_t block_count = decode_fixed_32(ptr);
    const uint32_t filter_id = decode_fixed_32(ptr);
    const uint32_t key_count = decode_fixed_32(ptr);

    if (compressor_id_ != 0 && (compressor_.id != compressor_id_ || compressor_.uncompress == nullptr ||
                                compressor_.get_uncompressed_length == nullptr)) {
        status_ = Status::corruption("IndexReader: compressor unavailable");
        return;
    }

    if (block_size_ == 0 || round_index_block_size(block_size_) != block_size_) {
        status_ = Status::corruption("IndexReader: invalid block size", std::to_string(block_size_));
        return;
    }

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

    std::string_view summary_view;
    status_ = read_exact(index_file_, summary_offset, summary_size, &summary_buffer_, &summary_view);
    if (!status_.is_ok()) { return; }

    summary_ = new IndexSummaryReader(summary_buffer_, comparator_);
    if (!summary_->valid()) {
        status_ = Status::corruption("IndexReader: invalid summary");
        return;
    }
    if (summary_->size() != block_count) {
        status_ = Status::corruption("IndexReader: summary block count mismatch");
        return;
    }

    for (size_t i = 0; i < summary_->size(); ++i) {
        const IndexSummaryEntry &entry = summary_->entry(i);
        if (entry.stored_size == 0 || entry.block_offset > summary_offset ||
            entry.stored_size > summary_offset - entry.block_offset) {
            status_ = Status::corruption("IndexReader: summary entry out of range", std::to_string(entry.block_offset));
            return;
        }
    }

    if (filter_id != 0) {
        std::string_view filter_view;
        status_ = read_exact(index_file_, filter_offset, filter_size, &filter_buffer_, &filter_view);
        if (!status_.is_ok()) { return; }

        FilterReader *parsed = new FilterReader(filter, filter_buffer_, filter_id, key_count);
        if (parsed->valid()) {
            filter_ = parsed;
        } else {
            delete parsed;
        }
    }

    valid_ = true;
    status_ = Status::ok();
}

Status IndexReader::read_block_(size_t block_index, std::string *stored_buf, std::string *plain_buf,
                                std::string_view *out) const {
    *out = std::string_view();
    if (!valid_ || summary_ == nullptr || block_index >= summary_->size()) {
        return Status::invalid_argument("IndexReader: block index out of range");
    }

    const IndexSummaryEntry &entry = summary_->entry(block_index);
    std::string_view stored;
    Status s = read_exact(index_file_, entry.block_offset, entry.stored_size, stored_buf, &stored);
    if (!s.is_ok()) { return s; }

    if (compressor_id_ == 0) {
        *out = stored;
        return Status::ok();
    }

    size_t uncompressed_size = 0;
    if (!compressor_.get_uncompressed_length(stored.data(), stored.size(), &uncompressed_size)) {
        return Status::corruption("IndexReader: bad compressed index block length");
    }
    if (uncompressed_size != block_size_) {
        return Status::corruption("IndexReader: unexpected uncompressed index block size",
                                  std::to_string(uncompressed_size));
    }
    plain_buf->resize(uncompressed_size);
    if (!compressor_.uncompress(stored.data(), stored.size(), plain_buf->data())) {
        return Status::corruption("IndexReader: index block decompression failed");
    }
    *out = std::string_view(plain_buf->data(), uncompressed_size);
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
    }

    bool load_block_(size_t block_index) {
        invalidate_();
        std::string_view block;
        status_ = reader_->read_block_(block_index, &stored_buf_, &plain_buf_, &block);
        if (!status_.is_ok()) { return false; }

        block_reader_ = new IndexBlockReader(block, reader_->block_size_);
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
    std::string stored_buf_;
    std::string plain_buf_;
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
