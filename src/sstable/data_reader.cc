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
#include "anchordb/compressor.h"
#include "anchordb/status.h"
#include "sstable/data_block.h"
#include "sstable/data_writer.h"
#include "util/coding.h"
#include "util/compressor_registry.h"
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
    if (view.size() < n) { return Status::corruption("DataReader: short read", std::to_string(view.size())); }
    if (view.data() != buf->data()) { std::memmove(buf->data(), view.data(), n); }
    *out = std::string_view(buf->data(), n);
    return Status::ok();
}

} // namespace

DataReader::DataReader(Env *env, const std::string &filename, uint64_t table_id, BlockCache *block_cache,
                       CompressorRegistry *compressor_registry, BatchReader *batch_reader)
    : env_(env), filename_(filename), table_id_(table_id), block_cache_(block_cache),
      compressor_registry_(compressor_registry), batch_reader_(batch_reader) {
    if (env_ == nullptr) {
        status_ = Status::invalid_argument("DataReader: null env");
        return;
    }
    if (block_cache_ == nullptr) {
        status_ = Status::invalid_argument("DataReader: null block cache");
        return;
    }
    if (filename_.empty()) {
        status_ = Status::invalid_argument("DataReader: missing data file name");
        return;
    }

    status_ = env_->get_file_size(filename_, &data_file_size_);
    if (!status_.is_ok()) { return; }
    if (data_file_size_ < kDataFileHeaderSize) {
        status_ = Status::corruption("DataReader: data file too small");
        return;
    }

    status_ = env_->new_rand_file(filename_, &data_file_);
    if (!status_.is_ok()) { return; }

    std::string header_buf;
    std::string_view header;
    status_ = read_exact(data_file_, 0, kDataFileHeaderSize, &header_buf, &header);
    if (!status_.is_ok()) { return; }
    status_ = validate_data_file_header(header);
    if (!status_.is_ok()) { return; }

    valid_ = true;
    status_ = Status::ok();
}

DataReader::~DataReader() {
    abort_read();
    delete data_file_;
}

void DataReader::abort_read() {
    if (read_state_ == ReadState::Pending && batch_reader_ != nullptr) { (void)batch_reader_->wait(); }
    reset_read_();
}

bool DataReader::read_completed() const { return read_state_ != ReadState::Pending || done_; }

bool DataReader::cache_lookup_(uint64_t offset, BlockCache::Handle *handle) const {
    const BlockCacheKey key{offset, table_id_, BlockType::Data};
    return block_cache_->get(key, handle).is_ok();
}

void DataReader::cache_store_(uint64_t offset, std::string_view block) const {
    const BlockCacheKey key{offset, table_id_, BlockType::Data};
    (void)block_cache_->put(key, block);
}

void DataReader::reset_read_() {
    read_state_ = ReadState::Idle;
    read_locator_ = DataBlockLocator();
    raw_buffer_.clear();
    plain_buffer_.clear();
    op_status_ = Status::ok();
    bytes_read_ = 0;
    done_ = false;
    pin_ = BlockCache::Handle();
}

Status DataReader::decode_block_(std::string_view frame, std::string *decoded) const {
    if (frame.size() < kDataBlockHeaderSize) { return Status::corruption("DataReader: truncated data block header"); }

    const uint8_t codec_id = static_cast<uint8_t>(frame[0]);
    const uint64_t uncompressed_size = decode_fixed_64(frame.data() + 4);
    const uint64_t stored_body_size = decode_fixed_64(frame.data() + 12);
    if (stored_body_size != frame.size() - kDataBlockHeaderSize) {
        return Status::corruption("DataReader: data block length mismatch");
    }
    if (uncompressed_size > kMaxDataBlockSize) { return Status::corruption("DataReader: data block too large"); }

    const char *stored = frame.data() + kDataBlockHeaderSize;
    const size_t stored_size = static_cast<size_t>(stored_body_size);
    if (codec_id == 0) {
        if (stored_body_size != uncompressed_size) {
            return Status::corruption("DataReader: data block length mismatch");
        }
        decoded->assign(stored, stored_size);
        return Status::ok();
    }

    Compressor codec;
    if (compressor_registry_ != nullptr) { codec = compressor_registry_->find(codec_id); }
    if (codec.id != codec_id || codec.uncompress == nullptr || codec.get_uncompressed_length == nullptr) {
        return Status::corruption("DataReader: compressor unavailable", std::to_string(codec_id));
    }
    size_t reported_size = 0;
    if (!codec.get_uncompressed_length(stored, stored_size, &reported_size)) {
        return Status::corruption("DataReader: bad compressed data block");
    }
    if (reported_size != uncompressed_size) { return Status::corruption("DataReader: data block length mismatch"); }
    decoded->resize(static_cast<size_t>(uncompressed_size));
    if (uncompressed_size != 0 && !codec.uncompress(stored, stored_size, decoded->data())) {
        return Status::corruption("DataReader: data block decompression failed");
    }
    return Status::ok();
}

Status DataReader::read_block_(const DataBlockLocator &locator, BlockCache::Handle *pin, std::string *scratch,
                               std::string_view *out) const {
    *out = std::string_view();
    if (pin == nullptr || scratch == nullptr) { return Status::invalid_argument("DataReader: null block output"); }
    *pin = BlockCache::Handle();
    if (cache_lookup_(locator.offset, pin)) {
        *out = pin->value();
        return Status::ok();
    }
    if (locator.size < kDataBlockHeaderSize || locator.size > std::numeric_limits<size_t>::max()) {
        return Status::corruption("DataReader: invalid data block size");
    }
    if (locator.offset > data_file_size_ || locator.size > data_file_size_ - locator.offset) {
        return Status::corruption("DataReader: data block out of range");
    }

    std::string frame_buf;
    std::string_view frame;
    Status s = read_exact(data_file_, locator.offset, static_cast<size_t>(locator.size), &frame_buf, &frame);
    if (!s.is_ok()) { return s; }
    s = decode_block_(frame, scratch);
    if (!s.is_ok()) { return s; }

    cache_store_(locator.offset, *scratch);
    *out = std::string_view(scratch->data(), scratch->size());
    return Status::ok();
}

Status DataReader::extract_entry_(std::string_view body, const DataBlockLocator &locator, std::string_view key,
                                  std::string *value) const {
    DataBlockReader block(body);
    if (!block.valid()) { return Status::corruption("DataReader: invalid data block"); }
    if (locator.slot >= block.size()) {
        return Status::corruption("DataReader: data slot out of range", std::to_string(locator.slot));
    }
    const DataBlockEntry record = block.entry(locator.slot);
    if (record.key != key) { return Status::corruption("DataReader: data record key mismatch"); }
    value->assign(record.value.data(), record.value.size());
    return Status::ok();
}

Status DataReader::get(std::string_view key, const DataBlockLocator &locator, std::string *value) const {
    if (value == nullptr) { return Status::invalid_argument("DataReader::get: null result"); }
    value->clear();
    if (!valid_) { return status_.is_ok() ? Status::corruption("DataReader: invalid data file") : status_; }

    BlockCache::Handle pin;
    std::string scratch;
    std::string_view body;
    Status s = read_block_(locator, &pin, &scratch, &body);
    if (!s.is_ok()) { return s; }
    return extract_entry_(body, locator, key, value);
}

Status DataReader::prepare_read(const DataBlockLocator &locator) {
    if (read_state_ != ReadState::Idle) { return Status::invalid_argument("DataReader: read already in progress"); }
    reset_read_();
    if (!valid_) { return status_.is_ok() ? Status::corruption("DataReader: invalid data file") : status_; }
    if (batch_reader_ == nullptr) { return Status::invalid_argument("DataReader: no batch reader"); }

    read_locator_ = locator;
    if (cache_lookup_(locator.offset, &pin_)) {
        read_state_ = ReadState::Ready;
        return Status::ok();
    }
    if (locator.size < kDataBlockHeaderSize || locator.size > std::numeric_limits<size_t>::max()) {
        reset_read_();
        return Status::corruption("DataReader: invalid data block size");
    }
    if (locator.offset > data_file_size_ || locator.size > data_file_size_ - locator.offset) {
        reset_read_();
        return Status::corruption("DataReader: data block out of range");
    }

    raw_buffer_.resize(static_cast<size_t>(locator.size));
    ReadOp op;
    op.file = data_file_->handle();
    op.offset = locator.offset;
    op.size = raw_buffer_.size();
    op.dst = raw_buffer_.data();
    op.status = &op_status_;
    op.bytes_read = &bytes_read_;
    op.done = &done_;
    if (!batch_reader_->add(op)) {
        reset_read_();
        return Status::invalid_argument("DataReader: batch reader busy");
    }
    read_state_ = ReadState::Pending;
    return Status::ok();
}

Status DataReader::resolve_read(std::string_view key, std::string *value) {
    if (value == nullptr) { return Status::invalid_argument("DataReader::resolve_read: null result"); }
    value->clear();
    if (read_state_ != ReadState::Ready && read_state_ != ReadState::Pending) {
        return Status::invalid_argument("DataReader: no read prepared");
    }

    std::string_view body;
    if (read_state_ == ReadState::Pending) {
        if (!done_) { return Status::invalid_argument("DataReader: data read not completed"); }
        if (!op_status_.is_ok()) {
            const Status s = op_status_;
            reset_read_();
            return s;
        }
        if (bytes_read_ != raw_buffer_.size()) {
            const Status s = Status::corruption("DataReader: short read", std::to_string(bytes_read_));
            reset_read_();
            return s;
        }
        Status s = decode_block_(raw_buffer_, &plain_buffer_);
        if (!s.is_ok()) {
            reset_read_();
            return s;
        }
        cache_store_(read_locator_.offset, plain_buffer_);
        body = plain_buffer_;
    } else {
        body = pin_.value();
    }

    Status s = extract_entry_(body, read_locator_, key, value);
    reset_read_();
    return s;
}

} // namespace ANCHORDB_NAMESPACE
