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

#include "data_reader.h"
#include "anchordb/anchordb_namespace.h"
#include "anchordb/comparator.h"
#include "anchordb/compressor.h"
#include "anchordb/env.h"
#include "anchordb/iterator.h"
#include "anchordb/status.h"
#include "sstable/data_block.h"
#include "sstable/data_writer.h"
#include "util/coding.h"
#include <cassert>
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
    if (view.size() < n) { return Status::corruption("DataReader: short read", std::to_string(view.size())); }
    if (view.data() != buf->data()) { std::memmove(buf->data(), view.data(), n); }
    *out = std::string_view(buf->data(), n);
    return Status::ok();
}

} // namespace

DataReader::DataReader(Env *env, const std::string &filename, const Comparator &comparator,
                       const Compressor &compressor)
    : comparator_(comparator), compressor_(compressor) {
    if (comparator_.compare == nullptr) { comparator_ = new_byte_wise_comparator(); }
    if (env == nullptr) {
        status_ = Status::invalid_argument("DataReader: null env");
        return;
    }

    status_ = env->get_file_size(filename, &file_size_);
    if (!status_.is_ok()) { return; }
    if (file_size_ < kDataFooterSize) {
        status_ = Status::corruption("DataReader: file too small");
        return;
    }

    status_ = env->new_rand_file(filename, &data_file_);
    if (!status_.is_ok()) { return; }

    std::string footer_buf;
    std::string_view footer;
    status_ = read_exact(data_file_, file_size_ - kDataFooterSize, kDataFooterSize, &footer_buf, &footer);
    if (!status_.is_ok()) { return; }
    if (footer.size() < kDataFooterSize) {
        status_ = Status::corruption("DataReader: footer short read", std::to_string(footer.size()));
        return;
    }

    if (std::memcmp(footer.data(), kDataMagic, sizeof(kDataMagic)) != 0) {
        status_ = Status::corruption("DataReader: footer magic mismatch");
        return;
    }

    const char *ptr = footer.data() + sizeof(kDataMagic);
    if (decode_fixed_32(ptr) != kDataFormatVersion) {
        status_ = Status::corruption("DataReader: footer version mismatch");
        return;
    }

    summary_offset_ = decode_fixed_64(ptr);
    const uint32_t summary_size = decode_fixed_32(ptr);
    compressor_id_ = decode_fixed_32(ptr);
    block_count_ = decode_fixed_32(ptr);

    if (compressor_id_ != 0 && (compressor_.id != compressor_id_ || compressor_.uncompress == nullptr ||
                                compressor_.get_uncompressed_length == nullptr)) {
        status_ = Status::corruption("DataReader: compressor unavailable");
        return;
    }

    const uint64_t blocks_end = file_size_ - kDataFooterSize;
    if (summary_offset_ > blocks_end || summary_size > blocks_end - summary_offset_) {
        status_ = Status::corruption("DataReader: summary out of range");
        return;
    }
    if (summary_size != blocks_end - summary_offset_) {
        status_ = Status::corruption("DataReader: summary does not end at footer");
        return;
    }

    std::string_view summary_view;
    status_ = read_exact(data_file_, summary_offset_, summary_size, &summary_buffer_, &summary_view);
    if (!status_.is_ok()) { return; }

    summary_ = new DataSummaryReader(summary_view, comparator_);
    if (!summary_->valid()) {
        status_ = Status::corruption("DataReader: invalid data summary");
        return;
    }
    if (summary_->size() != block_count_) {
        status_ = Status::corruption("DataReader: summary block count mismatch");
        return;
    }

    for (size_t i = 0; i < summary_->size(); ++i) {
        const DataSummaryEntry &entry = summary_->entry(i);
        if (entry.stored_size < kDataBlockHeaderSize || entry.block_offset > summary_offset_ ||
            entry.stored_size > summary_offset_ - entry.block_offset) {
            status_ = Status::corruption("DataReader: summary entry out of range", std::to_string(entry.block_offset));
            return;
        }
    }

    valid_ = true;
    status_ = Status::ok();
}

DataReader::~DataReader() {
    delete summary_;
    delete data_file_;
}

Status DataReader::read_block_(size_t block_index, std::string *stored_buf, std::string_view *out) const {
    *out = std::string_view();
    if (!valid_ || summary_ == nullptr || block_index >= summary_->size()) {
        return Status::invalid_argument("DataReader: block index out of range");
    }

    const DataSummaryEntry &entry = summary_->entry(block_index);
    return read_exact(data_file_, entry.block_offset, entry.stored_size, stored_buf, out);
}

class DataReaderIterator : public Iterator {
  public:
    DataReaderIterator(const DataReader *reader, Comparator comparator, Compressor compressor)
        : reader_(reader), comparator_(comparator), compressor_(compressor) {}
    ~DataReaderIterator() override { invalidate_(); }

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
        status_ = reader_->read_block_(block_index, &stored_buf_, &block);
        if (!status_.is_ok()) { return false; }

        block_reader_ = new DataBlockReader(block, compressor_);
        if (!block_reader_->valid()) {
            status_ = Status::corruption("DataReader: invalid data block", std::to_string(block_index));
            invalidate_();
            return false;
        }

        block_index_ = block_index;
        block_iter_ = block_reader_->new_iterator(comparator_);
        return true;
    }

    const DataReader *reader_;
    Comparator comparator_;
    Compressor compressor_;
    size_t block_index_ = 0;
    std::string stored_buf_;
    DataBlockReader *block_reader_ = nullptr;
    Iterator *block_iter_ = nullptr;
    Status status_;
};

Iterator *DataReader::new_iterator(Comparator comparator) const {
    if (!valid_) { return new_error_iterator(status_); }
    if (summary_ == nullptr || summary_->empty()) { return new_empty_iterator(); }
    if (comparator.compare == nullptr) { comparator = comparator_; }
    return new DataReaderIterator(this, comparator, compressor_);
}

} // namespace ANCHORDB_NAMESPACE
