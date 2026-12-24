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

#include "data_writer.h"
#include "anchordb/anchordb_namespace.h"
#include "anchordb/compressor.h"
#include "anchordb/status.h"
#include "sstable/data_block.h"
#include "util/coding.h"
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace ANCHORDB_NAMESPACE {

Status validate_data_file_header(std::string_view header) {
    if (header.size() < kDataFileHeaderSize) { return Status::corruption("DataWriter: file header too short"); }
    if (std::memcmp(header.data(), kDataMagic, sizeof(kDataMagic)) != 0) {
        return Status::corruption("DataWriter: file header magic mismatch");
    }
    if (static_cast<uint8_t>(header[sizeof(kDataMagic)]) != kDataFormatVersion) {
        return Status::corruption("DataWriter: file header version mismatch");
    }
    return Status::ok();
}

DataWriter::DataWriter(Env *env, const std::string &filename, size_t buffer_size, const Compressor &compressor,
                       int *compression_level, size_t block_size, size_t max_key_size)
    : compressor_(compressor), compression_level_(compression_level), data_block_builder_(block_size, max_key_size) {
    if (env == nullptr) {
        status_ = Status::invalid_argument("DataWriter: null env");
        return;
    }
    if (filename.empty()) {
        status_ = Status::invalid_argument("DataWriter: empty filename");
        return;
    }
    if (compressor_.id != 0) {
        if (compressor_.compress == nullptr || compressor_.uncompress == nullptr ||
            compressor_.get_uncompressed_length == nullptr) {
            status_ = Status::invalid_argument("DataWriter: invalid compressor");
            return;
        }
        const auto compressor_type = static_cast<CompressorType>(compressor_.id);
        if (!is_valid_compressor_type(compressor_type)) {
            status_ = Status::invalid_argument("DataWriter: unknown compressor id", std::to_string(compressor_.id));
            return;
        }
        compressor_id_ = compressor_type;
    } else if (compressor_.compress != nullptr) {
        status_ = Status::invalid_argument("DataWriter: invalid compressor");
        return;
    }

    status_ = env->new_writable_file(filename, &data_file_, buffer_size);
    if (!status_.is_ok()) { return; }

    char header[kDataFileHeaderSize];
    std::memcpy(header, kDataMagic, sizeof(kDataMagic));
    header[sizeof(kDataMagic)] = static_cast<char>(kDataFormatVersion);
    header[sizeof(kDataMagic) + 1] = 0;
    header[sizeof(kDataMagic) + 2] = 0;
    header[sizeof(kDataMagic) + 3] = 0;

    status_ = data_file_->append(std::string_view(header, kDataFileHeaderSize));
    if (!status_.is_ok()) { return; }
    offset_ = kDataFileHeaderSize;
}

void DataWriter::add_inline(std::string_view key, std::string_view value) {
    if (!status_.is_ok() || finished_) { return; }

    if (!data_block_builder_.add_inline(key, value)) {
        if (data_block_builder_.empty()) {
            status_ = Status::invalid_argument("DataWriter: entry too large for data block");
            return;
        }
        if (!data_block_builder_.sealed()) {
            status_ = Status::invalid_argument("DataWriter: key too large for data block");
            return;
        }
        flush_block_();
        if (!status_.is_ok()) { return; }
        if (!data_block_builder_.add_inline(key, value)) {
            status_ = Status::invalid_argument("DataWriter: entry too large for data block");
            return;
        }
    }
}

void DataWriter::add_blob(std::string_view key, const BlobHandle &handle) {
    if (!status_.is_ok() || finished_) { return; }

    if (!data_block_builder_.add_blob(key, handle)) {
        if (data_block_builder_.empty()) {
            status_ = Status::invalid_argument("DataWriter: entry too large for data block");
            return;
        }
        if (!data_block_builder_.sealed()) {
            status_ = Status::invalid_argument("DataWriter: key too large for data block");
            return;
        }
        flush_block_();
        if (!status_.is_ok()) { return; }
        if (!data_block_builder_.add_blob(key, handle)) {
            status_ = Status::invalid_argument("DataWriter: entry too large for data block");
            return;
        }
    }
}

void DataWriter::flush() {
    if (!status_.is_ok() || finished_ || data_block_builder_.empty()) { return; }
    flush_block_();
}

void DataWriter::flush_block_() {
    std::string_view body = data_block_builder_.finish();
    std::string_view stored = body;
    if (compressor_id_ != CompressorType::None) {
        int *level = compression_level_ != nullptr ? compression_level_ : &default_compression_level_;
        if (!compressor_.compress(body.data(), body.size(), &compressed_block_, level)) {
            status_ = Status::io_error("DataWriter: block compression failed");
            return;
        }
        stored = compressed_block_;
    }

    char header[kDataBlockHeaderSize];
    header[0] = static_cast<char>(static_cast<uint8_t>(compressor_id_));
    header[1] = 0;
    header[2] = 0;
    header[3] = 0;
    char *ptr = write_fixed_64(header + 4, body.size());
    ptr = write_fixed_64(ptr, stored.size());

    status_ = data_file_->append(std::string_view(header, kDataBlockHeaderSize));
    if (status_.is_ok()) { status_ = data_file_->append(stored); }
    if (!status_.is_ok()) { return; }

    last_block_offset_ = offset_;
    last_block_size_ = kDataBlockHeaderSize + stored.size();
    offset_ += last_block_size_;
    ++block_count_;
    compressed_block_.clear();
    data_block_builder_.reset();
}

void DataWriter::finish() {
    if (!status_.is_ok() || finished_) { return; }

    if (!data_block_builder_.empty()) {
        flush_block_();
        if (!status_.is_ok()) { return; }
    }

    Status sync_status = data_file_->sync();
    Status close_status = data_file_->close();
    delete data_file_;
    data_file_ = nullptr;
    if (status_.is_ok()) { status_ = sync_status; }
    if (status_.is_ok()) { status_ = close_status; }
    if (!status_.is_ok()) { return; }

    finished_ = true;
}

} // namespace ANCHORDB_NAMESPACE
