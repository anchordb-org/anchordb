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
#include <string_view>

namespace ANCHORDB_NAMESPACE {

DataWriter::DataWriter(Env *env, const std::string &filename, size_t buffer_size, const Compressor &compressor,
                       int *compression_level, size_t block_size, size_t max_key_size)
    : target_block_size_(block_size), compressor_(compressor), compression_level_(compression_level),
      data_block_builder_(compressor_, target_block_size_, compression_level, max_key_size),
      summary_builder_(data_block_builder_.target_size(), max_key_size) {
    if (env == nullptr) {
        status_ = Status::invalid_argument("DataWriter: null env");
        return;
    }
    if (filename.empty()) {
        status_ = Status::invalid_argument("DataWriter: empty filename");
        return;
    }
    if (compressor_.compress != nullptr &&
        (compressor_.id == 0 || compressor_.uncompress == nullptr || compressor_.get_uncompressed_length == nullptr)) {
        status_ = Status::invalid_argument("DataWriter: invalid compressor");
        return;
    }
    status_ = env->new_writable_file(filename, &data_file_, buffer_size);
}

void DataWriter::add(std::string_view key, std::string_view value) {
    if (!status_.is_ok() || finished_) { return; }

    if (!data_block_builder_.add(key, value)) {
        if (data_block_builder_.empty()) {
            if (data_block_builder_.sealed()) { data_block_builder_.reset(); }
            status_ = Status::invalid_argument("DataWriter: entry too large for data block");
            return;
        }
        if (!data_block_builder_.sealed()) {
            status_ = Status::invalid_argument("DataWriter: key too large for data block");
            return;
        }
        flush_block_();
        if (!status_.is_ok()) { return; }
        if (!data_block_builder_.add(key, value)) {
            status_ = Status::invalid_argument("DataWriter: entry too large for data block");
            return;
        }
    }
}

void DataWriter::flush_block_() {
    std::string_view block = data_block_builder_.finish();
    if (!summary_builder_.add(data_block_builder_.last_key(), offset_, static_cast<uint32_t>(block.size()))) {
        status_ = Status::invalid_argument("DataWriter: separator key too large for data summary");
        return;
    }

    status_ = data_file_->append(block);
    if (!status_.is_ok()) { return; }

    offset_ += block.size();
    ++block_count_;
    data_block_builder_.reset();
}

void DataWriter::finish() {
    if (!status_.is_ok() || finished_) { return; }

    if (!data_block_builder_.empty()) {
        flush_block_();
        if (!status_.is_ok()) { return; }
    }

    std::string_view summary = summary_builder_.finish();
    if (block_count_ > UINT32_MAX || summary.size() > UINT32_MAX) {
        status_ = Status::invalid_argument("DataWriter: data summary too large");
        return;
    }
    const uint64_t summary_offset = offset_;
    const uint32_t summary_size = static_cast<uint32_t>(summary.size());

    status_ = data_file_->append(summary);
    if (!status_.is_ok()) { return; }
    offset_ += summary.size();

    char footer[kDataFooterSize];
    char *ptr = footer;

    std::memcpy(ptr, kDataMagic, sizeof(kDataMagic));
    ptr += sizeof(kDataMagic);
    ptr = write_fixed_32(ptr, kDataFormatVersion);
    ptr = write_fixed_64(ptr, summary_offset);
    ptr = write_fixed_32(ptr, summary_size);
    ptr = write_fixed_32(ptr, compressor_.compress != nullptr ? compressor_.id : 0);
    ptr = write_fixed_32(ptr, static_cast<uint32_t>(block_count_));

    status_ = data_file_->append(std::string_view(footer, kDataFooterSize));
    if (status_.is_ok()) { status_ = data_file_->sync(); }
    Status close_status = data_file_->close();
    delete data_file_;
    data_file_ = nullptr;
    if (status_.is_ok()) { status_ = close_status; }
    if (!status_.is_ok()) { return; }

    finished_ = true;
}

} // namespace ANCHORDB_NAMESPACE
