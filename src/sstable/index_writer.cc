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

#include "index_writer.h"
#include "anchordb/anchordb_namespace.h"
#include "util/coding.h"
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace ANCHORDB_NAMESPACE {

IndexWriter::IndexWriter(Env *env, const std::string &filename, size_t buffer_size, const Compressor &compressor,
                         const Filter &filter, int *compression_level, size_t block_size, size_t max_key_size)
    : block_size_(static_cast<uint32_t>(round_index_block_size(block_size))), filter_id_(filter.id),
      compressor_(compressor), compression_level_(compression_level), index_block_builder_(block_size_, max_key_size),
      summary_builder_(block_size_, max_key_size), filter_builder_(filter) {
    if (env == nullptr) {
        status_ = Status::invalid_argument("IndexWriter: null env");
        return;
    }
    if (filename.empty()) {
        status_ = Status::invalid_argument("IndexWriter: empty filename");
        return;
    }
    if (compressor_.compress != nullptr &&
        (compressor_.id == 0 || compressor_.uncompress == nullptr || compressor_.get_uncompressed_length == nullptr)) {
        status_ = Status::invalid_argument("IndexWriter: invalid compressor");
        return;
    }
    status_ = env->new_writable_file(filename, &index_file_, buffer_size);
}

void IndexWriter::add(std::string_view key, IndexValueHandle handle, uint64_t timestamp) {
    if (!status_.is_ok() || finished_) { return; }

    if (!index_block_builder_.add(key, handle, timestamp)) {
        if (index_block_builder_.empty()) {
            if (index_block_builder_.sealed()) { index_block_builder_.reset(); }
            status_ = Status::invalid_argument("IndexWriter: entry too large for index block");
            return;
        }
        if (!index_block_builder_.sealed()) {
            status_ = Status::invalid_argument("IndexWriter: key too large for index block");
            return;
        }
        flush_block_();
        if (!status_.is_ok()) { return; }
        if (!index_block_builder_.add(key, handle, timestamp)) {
            status_ = Status::invalid_argument("IndexWriter: entry too large for index block");
            return;
        }
    }

    filter_builder_.add(key);
}

void IndexWriter::flush_block_() {
    std::string_view block = index_block_builder_.finish();
    std::string_view stored = block;
    if (compressor_.compress != nullptr) {
        int *level = compression_level_ != nullptr ? compression_level_ : &default_compression_level_;
        if (!compressor_.compress(block.data(), block.size(), &compressed_block_, level)) {
            status_ = Status::io_error(std::string_view("IndexWriter: block compression failed"));
            return;
        }
        stored = compressed_block_;
    }

    if (!summary_builder_.add(index_block_builder_.last_key(), offset_, static_cast<uint32_t>(stored.size()))) {
        status_ = Status::invalid_argument("IndexWriter: separator key too large for summary");
        return;
    }

    status_ = index_file_->append(stored);
    if (!status_.is_ok()) { return; }

    offset_ += stored.size();
    ++block_count_;
    compressed_block_.clear();
    index_block_builder_.reset();
}

void IndexWriter::finish() {
    if (!status_.is_ok() || finished_) { return; }

    if (!index_block_builder_.empty()) {
        flush_block_();
        if (!status_.is_ok()) { return; }
    }

    std::string_view summary = summary_builder_.finish();
    std::string_view filter = filter_builder_.finish();
    if (block_count_ > UINT32_MAX || summary.size() > UINT32_MAX || filter.size() > UINT32_MAX) {
        status_ = Status::invalid_argument("IndexWriter: summary or filter too large");
        return;
    }

    const uint64_t summary_offset = offset_;
    const uint32_t summary_size = static_cast<uint32_t>(summary.size());
    const uint64_t filter_offset = offset_ + summary.size();
    const uint32_t filter_size = static_cast<uint32_t>(filter.size());

    status_ = index_file_->append(summary);
    if (status_.is_ok()) { status_ = index_file_->append(filter); }
    if (!status_.is_ok()) { return; }

    char footer[kIndexFooterSize];
    char *ptr = footer;

    std::memcpy(ptr, kIndexMagic, sizeof(kIndexMagic));
    ptr += sizeof(kIndexMagic);
    ptr = write_fixed_32(ptr, kIndexFormatVersion);
    ptr = write_fixed_64(ptr, summary_offset);
    ptr = write_fixed_32(ptr, summary_size);
    ptr = write_fixed_64(ptr, filter_offset);
    ptr = write_fixed_32(ptr, filter_size);
    ptr = write_fixed_32(ptr, compressor_.compress != nullptr ? compressor_.id : 0);
    ptr = write_fixed_32(ptr, block_size_);
    ptr = write_fixed_32(ptr, static_cast<uint32_t>(block_count_));
    ptr = write_fixed_32(ptr, filter_builder_.enabled() ? filter_id_ : 0);
    ptr = write_fixed_32(ptr, static_cast<uint32_t>(filter_builder_.size()));

    status_ = index_file_->append(std::string_view(footer, kIndexFooterSize));
    if (status_.is_ok()) { status_ = index_file_->sync(); }
    Status close_status = index_file_->close();
    delete index_file_;
    index_file_ = nullptr;
    if (status_.is_ok()) { status_ = close_status; }
    if (!status_.is_ok()) { return; }

    finished_ = true;
}

} // namespace ANCHORDB_NAMESPACE
