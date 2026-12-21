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
#include "index_writer.h"
#include "util/coding.h"
#include <cstring>
#include <string_view>

namespace ANCHORDB_NAMESPACE {

IndexWriter::IndexWriter(Env *env, const std::string &filename, const Compressor &compressor, const Filter &filter,
                         int *compression_level, size_t block_size, size_t max_key_size)
    : block_size_(static_cast<uint32_t>(round_index_block_size(block_size))), filter_id_(filter.id),
      compressor_(compressor), level_(compression_level), index_block_builder_(block_size_, max_key_size),
      summary_builder_(block_size_, max_key_size), filter_builder_(filter) {
    if (env == nullptr) {
        status_ = Status::invalid_argument("IndexWriter: null env");
        return;
    }
    if (filename.empty()) {
        status_ = Status::invalid_argument("IndexWriter: empty filename");
        return;
    }
    status_ = env->new_writable_file(filename, &index_file_);
}

IndexWriter::~IndexWriter() { close_index_(); }

void IndexWriter::close_index_() {
    if (index_file_ == nullptr) { return; }
    (void)index_file_->close();
    delete index_file_;
    index_file_ = nullptr;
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
        if (!compressor_.compress(block.data(), block.size(), &compressed_block_, level_)) {
            status_ = Status::io_error(std::string_view("index writer: block compression failed"));
            return;
        }
        stored = compressed_block_;
    }

    if (!summary_builder_.add(index_block_builder_.last_key(), static_cast<uint32_t>(offset_),
                              static_cast<uint32_t>(stored.size()))) {
        status_ = Status::invalid_argument("index writer: separator key too large for summary");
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

    const uint64_t summary_offset = offset_;
    const uint32_t summary_size = static_cast<uint32_t>(summary.size());
    const uint64_t filter_offset = offset_ + summary.size();
    const uint32_t filter_size = static_cast<uint32_t>(filter.size());

    status_ = index_file_->append(summary);
    if (status_.is_ok()) { status_ = index_file_->append(filter); }
    if (!status_.is_ok()) { return; }

    char footer[kIndexFooterSize];
    std::memcpy(footer, kIndexMagic, sizeof(kIndexMagic));
    encode_fixed_32(footer + sizeof(uint32_t), kIndexFormatVersion);
    encode_fixed_64(footer + 8, summary_offset);
    encode_fixed_32(footer + 16, summary_size);
    encode_fixed_64(footer + 20, filter_offset);
    encode_fixed_32(footer + 28, filter_size);
    encode_fixed_32(footer + 32, compressor_.id);
    encode_fixed_32(footer + 36, block_size_);
    encode_fixed_32(footer + 40, static_cast<uint32_t>(block_count_));
    encode_fixed_32(footer + 44, filter_builder_.enabled() ? filter_id_ : 0);
    encode_fixed_32(footer + 48, static_cast<uint32_t>(filter_builder_.size()));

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
