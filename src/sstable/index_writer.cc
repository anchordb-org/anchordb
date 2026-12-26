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
#include "util/crc32.h"
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>

namespace ANCHORDB_NAMESPACE {

IndexWriter::IndexWriter(Env *env, const std::string &filename, size_t buffer_size, const Compressor &compressor,
                         const Filter &filter, int compression_level, size_t block_size, size_t max_key_size)
    : compressor_(compressor), compression_level_(compression_level), index_block_builder_(block_size, max_key_size),
      summary_builder_(max_key_size), filter_builder_(filter) {
    if (env == nullptr) {
        status_ = Status::invalid_argument("IndexWriter: null env");
        return;
    }
    if (filename.empty()) {
        status_ = Status::invalid_argument("IndexWriter: empty filename");
        return;
    }
    if (compressor_.id != 0) {
        if (compressor_.compress == nullptr || compressor_.uncompress == nullptr ||
            compressor_.get_uncompressed_length == nullptr) {
            status_ = Status::invalid_argument("IndexWriter: invalid compressor");
            return;
        }
        const auto compressor_type = static_cast<CompressorType>(compressor_.id);
        if (!is_valid_compressor_type(compressor_type)) {
            status_ = Status::invalid_argument("IndexWriter: unknown compressor id", std::to_string(compressor_.id));
            return;
        }
        compressor_id_ = compressor_type;
    } else if (compressor_.compress != nullptr) {
        status_ = Status::invalid_argument("IndexWriter: invalid compressor");
        return;
    }
    if (filter_builder_.enabled()) {
        if (filter.id == 0) {
            status_ = Status::invalid_argument("IndexWriter: invalid filter");
            return;
        }
        filter_id_ = static_cast<FilterType>(filter.id);
        if (filter_id_ == FilterType::None) {
            status_ = Status::invalid_argument("IndexWriter: invalid filter");
            return;
        }
    }
    status_ = env->new_writable_file(filename, &index_file_, buffer_size);
}

void IndexWriter::add(std::string_view key, EntryType type, uint64_t timestamp, uint64_t data_block_offset,
                      uint64_t data_block_size, uint32_t data_slot_index) {
    if (!status_.is_ok() || finished_) { return; }

    if (type == EntryType::Tombstone) {
        data_block_offset = 0;
        data_block_size = 0;
        data_slot_index = 0;
    }

    if (!index_block_builder_.add(key, type, timestamp, data_block_offset, data_block_size, data_slot_index)) {
        if (index_block_builder_.empty()) {
            status_ = Status::invalid_argument("IndexWriter: entry too large for index block");
            return;
        }
        if (!index_block_builder_.sealed()) {
            status_ = Status::invalid_argument("IndexWriter: key too large for index block");
            return;
        }
        flush_block_();
        if (!status_.is_ok()) { return; }
        if (!index_block_builder_.add(key, type, timestamp, data_block_offset, data_block_size, data_slot_index)) {
            status_ = Status::invalid_argument("IndexWriter: entry too large for index block");
            return;
        }
    }

    filter_builder_.add(key);
}

void IndexWriter::flush_block_() {
    std::string_view block = index_block_builder_.finish();
    std::string_view stored = block;
    CompressorType block_compressor_id = CompressorType::None;
    if (compressor_id_ != CompressorType::None) {
        if (!compressor_.compress(block.data(), block.size(), &compressed_block_, &compression_level_)) {
            status_ = Status::io_error("IndexWriter: block compression failed");
            return;
        }
        // Only store compressed bytes when they actually shrink the block;
        // otherwise fall back to the uncompressed body.
        if (compressed_block_.size() < block.size()) {
            stored = compressed_block_;
            block_compressor_id = compressor_id_;
        }
    }

    const size_t frame_size = kIndexBlockHeaderSize + stored.size();
    if (!summary_builder_.add(index_block_builder_.last_key(), offset_, frame_size)) {
        status_ = Status::invalid_argument("IndexWriter: separator key too large for summary");
        return;
    }

    char header[kIndexBlockHeaderSize];
    header[0] = static_cast<char>(static_cast<uint8_t>(block_compressor_id));
    status_ = index_file_->append(std::string_view(header, kIndexBlockHeaderSize));
    if (status_.is_ok()) { status_ = index_file_->append(stored); }
    if (!status_.is_ok()) { return; }

    offset_ += frame_size;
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
    if (block_count_ > std::numeric_limits<uint32_t>::max() ||
        filter_builder_.key_count() > std::numeric_limits<uint32_t>::max()) {
        status_ = Status::invalid_argument("IndexWriter: summary or filter too large");
        return;
    }

    const uint64_t summary_offset = offset_;
    const uint64_t summary_size = summary.size();
    const uint64_t filter_offset = offset_ + summary_size;
    const uint64_t filter_size = filter.size();

    status_ = index_file_->append(summary);
    if (status_.is_ok()) { status_ = index_file_->append(filter); }
    if (!status_.is_ok()) { return; }

    char footer[kIndexFooterSize];
    char *ptr = footer;

    std::memcpy(ptr, kIndexMagic, sizeof(kIndexMagic));
    ptr += sizeof(kIndexMagic);
    *ptr++ = static_cast<char>(kIndexFormatVersion);
    *ptr++ = static_cast<char>(static_cast<uint8_t>(compressor_id_));
    *ptr++ = static_cast<char>(static_cast<uint8_t>(filter_id_));
    *ptr++ = 0;
    ptr = write_fixed_64(ptr, summary_offset);
    ptr = write_fixed_64(ptr, summary_size);
    ptr = write_fixed_64(ptr, filter_offset);
    ptr = write_fixed_64(ptr, filter_size);
    ptr = write_fixed_32(ptr, static_cast<uint32_t>(block_count_));
    ptr = write_fixed_32(ptr, static_cast<uint32_t>(filter_builder_.key_count()));
    const uint32_t crc = mask(value(footer, static_cast<size_t>(ptr - footer)));
    ptr = write_fixed_32(ptr, crc);

    const size_t footer_size = static_cast<size_t>(ptr - footer);
    status_ = index_file_->append(std::string_view(footer, footer_size));
    if (status_.is_ok()) {
        offset_ += summary_size + filter_size + footer_size;
        status_ = index_file_->sync();
    }
    Status close_status = index_file_->close();
    delete index_file_;
    index_file_ = nullptr;
    if (status_.is_ok()) { status_ = close_status; }
    if (!status_.is_ok()) { return; }

    finished_ = true;
}

} // namespace ANCHORDB_NAMESPACE
