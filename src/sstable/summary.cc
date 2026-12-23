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
#include "anchordb/comparator.h"
#include "sstable/summary.h"
#include "util/coding.h"
#include "util/crc32.h"
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>

namespace ANCHORDB_NAMESPACE {

namespace {

bool decode_entry(const char *begin, const char *end, SummaryEntry *entry) {
    const char *p = begin;

    uint32_t key_len = 0;
    p = get_varint_32_ptr(p, end, &key_len);
    if (p == nullptr || static_cast<size_t>(end - p) < static_cast<size_t>(key_len)) { return false; }

    entry->key = std::string_view(p, key_len);
    p += key_len;

    p = get_varint_64_ptr(p, end, &entry->block_offset);
    if (p == nullptr) { return false; }

    p = get_varint_64_ptr(p, end, &entry->stored_size);
    if (p == nullptr) { return false; }

    return p == end;
}

} // namespace

bool SummaryBuilder::add(std::string_view key, uint64_t block_offset, uint64_t stored_size) {
    if (key.size() > max_key_size_ || key.size() > std::numeric_limits<uint32_t>::max()) { return false; }
    if (offsets_.size() >= std::numeric_limits<uint32_t>::max()) { return false; }
    if (entries_.size() > std::numeric_limits<uint32_t>::max()) { return false; }

    const auto entry_offset = static_cast<uint32_t>(entries_.size());
    char varint[10];

    char *p = encode_varint_32(varint, static_cast<uint32_t>(key.size()));
    entries_.append(varint, static_cast<size_t>(p - varint));
    entries_.append(key.data(), key.size());

    p = encode_varint_64(varint, block_offset);
    entries_.append(varint, static_cast<size_t>(p - varint));

    p = encode_varint_64(varint, stored_size);
    entries_.append(varint, static_cast<size_t>(p - varint));

    offsets_.push_back(entry_offset);
    return true;
}

std::string_view SummaryBuilder::finish() {
    block_.clear();
    block_.reserve(entries_.size() + offsets_.size() * sizeof(uint32_t) + kSummaryTrailerSize);
    block_.append(entries_);
    for (uint32_t offset : offsets_) { put_fixed_32(&block_, offset); }
    put_fixed_32(&block_, static_cast<uint32_t>(offsets_.size()));
    const uint32_t crc = mask(value(block_.data(), block_.size()));
    put_fixed_32(&block_, crc);
    return block_;
}

void SummaryBuilder::reset() noexcept {
    entries_.clear();
    block_.clear();
    offsets_.clear();
}

SummaryReader::SummaryReader(std::string_view summary, Comparator comparator)
    : summary_(summary), comparator_(comparator) {
    if (comparator_.compare == nullptr) { comparator_ = new_byte_wise_comparator(); }
    if (summary_.size() < kSummaryTrailerSize) { return; }

    const char *data = summary_.data();
    const char *crc_pos = data + summary_.size() - sizeof(uint32_t);
    const uint32_t stored_crc = decode_fixed_32(crc_pos);
    if (mask(value(data, summary_.size() - sizeof(uint32_t))) != stored_crc) { return; }

    entry_count_ = decode_fixed_32(data + summary_.size() - kSummaryTrailerSize);
    const size_t offsets_size = static_cast<size_t>(entry_count_) * sizeof(uint32_t);
    if (offsets_size > summary_.size() - kSummaryTrailerSize) { return; }

    offsets_offset_ = summary_.size() - kSummaryTrailerSize - offsets_size;
    entries_size_ = offsets_offset_;

    if (entry_count_ == 0) {
        if (entries_size_ != 0) { return; }
        valid_ = true;
        return;
    }

    uint32_t previous_offset = 0;
    for (size_t i = 0; i < entry_count_; ++i) {
        const uint32_t offset = offset_at(i);
        if (offset >= entries_size_) { return; }
        if (i == 0) {
            if (offset != 0) { return; }
        } else if (offset <= previous_offset) {
            return;
        }
        previous_offset = offset;
    }

    const char *entries_end = data + entries_size_;
    for (size_t i = 0; i < entry_count_; ++i) {
        const char *begin = data + offset_at(i);
        const char *end = i + 1 < entry_count_ ? data + offset_at(i + 1) : entries_end;
        SummaryEntry entry;
        if (!decode_entry(begin, end, &entry)) { return; }
    }

    valid_ = true;
}

uint32_t SummaryReader::offset_at(size_t index) const noexcept {
    return decode_fixed_32(summary_.data() + offsets_offset_ + (index * sizeof(uint32_t)));
}

bool SummaryReader::seek(std::string_view target, uint64_t *block_offset, uint64_t *stored_size) const {
    if (!valid_) { return false; }

    const size_t index = lower_bound(target);
    if (index >= entry_count_) { return false; }

    const SummaryEntry found = entry(index);
    if (block_offset != nullptr) { *block_offset = found.block_offset; }
    if (stored_size != nullptr) { *stored_size = found.stored_size; }
    return true;
}

size_t SummaryReader::lower_bound(std::string_view target) const {
    if (!valid_) { return 0; }

    size_t low = 0;
    size_t high = entry_count_;
    while (low < high) {
        const size_t mid = low + (high - low) / 2;
        if (comparator_.compare(key(mid), target) < 0) {
            low = mid + 1;
        } else {
            high = mid;
        }
    }
    return low;
}

SummaryEntry SummaryReader::entry(size_t index) const {
    assert(valid_);
    assert(index < entry_count_);

    const char *begin = summary_.data() + offset_at(index);
    const char *end =
        index + 1 < entry_count_ ? summary_.data() + offset_at(index + 1) : summary_.data() + entries_size_;
    SummaryEntry result;
    const bool decoded = decode_entry(begin, end, &result);
    assert(decoded);
    (void)decoded;
    return result;
}

std::string_view SummaryReader::key(size_t index) const {
    assert(valid_);
    assert(index < entry_count_);

    const char *begin = summary_.data() + offset_at(index);
    const char *end = summary_.data() + entries_size_;
    uint32_t key_len = 0;
    const char *key_data = get_varint_32_ptr(begin, end, &key_len);
    if (key_data == nullptr) { return std::string_view(); }
    return std::string_view(key_data, key_len);
}

namespace {

class SummaryIter final : public Iterator {
  public:
    SummaryIter(const SummaryReader &reader, Comparator comparator)
        : reader_(reader), comparator_(comparator), index_(reader.size()) {}

    bool valid() const override { return index_ < reader_.size(); }

    void seek_to_first() override { index_ = reader_.empty() ? reader_.size() : 0; }

    void seek_to_last() override { index_ = reader_.empty() ? reader_.size() : reader_.size() - 1; }

    void seek(std::string_view target) override {
        size_t low = 0;
        size_t high = reader_.size();
        while (low < high) {
            const size_t mid = low + (high - low) / 2;
            if (comparator_.compare(reader_.key(mid), target) < 0) {
                low = mid + 1;
            } else {
                high = mid;
            }
        }
        index_ = low;
    }

    void next() override {
        assert(valid());
        ++index_;
    }

    void prev() override {
        assert(valid());
        index_ = index_ == 0 ? reader_.size() : index_ - 1;
    }

    std::string_view key() const override {
        assert(valid());
        return reader_.key(index_);
    }

    std::string_view value() const override {
        assert(valid());
        const SummaryEntry entry = reader_.entry(index_);
        char *p = value_buf_;
        p = encode_varint_64(p, entry.block_offset);
        p = encode_varint_64(p, entry.stored_size);
        value_ = std::string_view(value_buf_, static_cast<size_t>(p - value_buf_));
        return value_;
    }

    Status status() const override { return Status::ok(); }

  private:
    const SummaryReader &reader_;
    Comparator comparator_;
    size_t index_;
    mutable std::string_view value_;
    mutable char value_buf_[10 + 10]{};
};

} // namespace

Iterator *SummaryReader::new_iterator(Comparator comparator) const {
    if (!valid_) { return new_error_iterator(Status::corruption("bad index summary contents")); }
    if (empty()) { return new_empty_iterator(); }
    if (comparator.compare == nullptr) { comparator = comparator_; }
    return new SummaryIter(*this, comparator);
}

} // namespace ANCHORDB_NAMESPACE
