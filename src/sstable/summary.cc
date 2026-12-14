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

#include "sstable/summary.h"
#include "anchordb/anchordb_namespace.h"
#include "anchordb/comparator.h"
#include "util/coding.h"
#include "util/crc32.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <vector>

namespace ANCHORDB_NAMESPACE {

SummaryBuilder::SummaryBuilder(uint32_t block_size, uint32_t compressor_id, size_t max_key_size)
    : block_size_(block_size), compressor_id_(compressor_id), max_key_size_(max_key_size) {
    buffer_.resize(256);
}

void SummaryBuilder::write_header_() {
    char header_buf[kSummaryHeaderSize];
    std::memcpy(header_buf + sizeof(uint32_t), kSummaryMagic, sizeof(kSummaryMagic));
    encode_fixed_32(header_buf + 2 * sizeof(uint32_t), kSummaryFormatVersion);
    encode_fixed_32(header_buf + 3 * sizeof(uint32_t), compressor_id_);
    encode_fixed_32(header_buf + 4 * sizeof(uint32_t), block_size_);
    encode_fixed_32(header_buf + 5 * sizeof(uint32_t), entry_count_);
    uint32_t crc = mask(value(header_buf + sizeof(uint32_t), 5 * sizeof(uint32_t)));
    encode_fixed_32(header_buf, crc);
    std::memcpy(buffer_.data(), header_buf, kSummaryHeaderSize);
}

bool SummaryBuilder::add(std::string_view key, uint32_t block_offset, uint32_t size) {
    if (key.size() > max_key_size_) { return false; }

    size_t needed = sizeof(uint16_t) + key.size() + (2 * sizeof(uint32_t));
    if (offset_ + needed >= buffer_.size()) {
        size_t new_size = std::max(buffer_.size() * 2, offset_ + needed);
        buffer_.resize(new_size);
    }

    char scratch[4];
    encode_fixed_16(scratch, static_cast<uint16_t>(key.size()));
    std::memcpy(buffer_.data() + offset_, scratch, sizeof(uint16_t));
    offset_ += sizeof(uint16_t);
    std::memcpy(buffer_.data() + offset_, key.data(), key.size());
    offset_ += key.size();
    encode_fixed_32(scratch, block_offset);
    std::memcpy(buffer_.data() + offset_, scratch, sizeof(uint32_t));
    offset_ += sizeof(uint32_t);
    encode_fixed_32(scratch, size);
    std::memcpy(buffer_.data() + offset_, scratch, sizeof(uint32_t));
    offset_ += sizeof(uint32_t);

    ++entry_count_;
    return true;
}

SummaryReader::SummaryReader(std::string_view buffer, Comparator comparator)
    : comparator_(comparator), block_size_(0), compressor_id_(0), valid_(true) {
    if (comparator_.compare == nullptr) { comparator_ = new_byte_wise_comparator(); }

    const char *p = buffer.data();
    const char *limit = p + buffer.size();

    if (static_cast<size_t>(limit - p) < kSummaryHeaderSize) {
        valid_ = false;
        return;
    }

    uint32_t stored_crc = decode_fixed_32(p);
    if (mask(value(p + sizeof(uint32_t), 5 * sizeof(uint32_t))) != stored_crc) {
        valid_ = false;
        return;
    }

    if (std::memcmp(p + sizeof(uint32_t), kSummaryMagic, sizeof(kSummaryMagic)) != 0) {
        valid_ = false;
        return;
    }

    if (decode_fixed_32(p + 2 * sizeof(uint32_t)) != kSummaryFormatVersion) {
        valid_ = false;
        return;
    }
    compressor_id_ = decode_fixed_32(p + 3 * sizeof(uint32_t));
    block_size_ = decode_fixed_32(p + 4 * sizeof(uint32_t));
    size_t entry_count = decode_fixed_32(p + 5 * sizeof(uint32_t));
    p += kSummaryHeaderSize;
    if (block_size_ == 0) {
        valid_ = false;
        return;
    }

    entries_.reserve(entry_count);
    while (p < limit) {
        if (static_cast<size_t>(limit - p) < sizeof(uint16_t)) {
            valid_ = false;
            break;
        }
        const uint16_t key_len = decode_fixed_16(p);
        p += sizeof(uint16_t);

        if (static_cast<size_t>(limit - p) < static_cast<size_t>(key_len) + 2 * sizeof(uint32_t)) {
            valid_ = false;
            break;
        }

        SummaryEntry entry;
        entry.key = std::string_view(p, key_len);
        p += key_len;
        entry.block_offset = decode_fixed_32(p);
        p += sizeof(uint32_t);
        entry.stored_size = decode_fixed_32(p);
        p += sizeof(uint32_t);

        entries_.push_back(entry);
    }

    if (!valid_) { entries_.clear(); }
}

bool SummaryReader::seek(std::string_view target, uint64_t *block_offset, uint32_t *block_size) const {
    if (!valid_ || entries_.empty()) { return false; }

    const size_t lo = lower_bound(target);
    if (lo == entries_.size()) { return false; }

    if (block_offset != nullptr) { *block_offset = entries_[lo].block_offset; }
    if (block_size != nullptr) { *block_size = entries_[lo].stored_size; }
    return true;
}

size_t SummaryReader::lower_bound(std::string_view target) const {
    if (!valid_) { return entries_.size(); }

    size_t lo = 0;
    size_t hi = entries_.size();
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        if (comparator_.compare(entries_[mid].key, target) < 0) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

} // namespace ANCHORDB_NAMESPACE
