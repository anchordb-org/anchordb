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

#include "sstable/index_block.h"
#include "anchordb/anchordb_namespace.h"
#include "db/db_format.h"
#include "util/coding.h"
#include "util/crc32.h"
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>

namespace ANCHORDB_NAMESPACE {

namespace {

bool decode_entry(const char *begin, const char *end, IndexBlockEntry *entry) {
    const char *p = begin;

    uint32_t key_len = 0;
    p = get_varint_32_ptr(p, end, &key_len);
    if (p == nullptr || static_cast<size_t>(end - p) < static_cast<size_t>(key_len)) { return false; }

    entry->key = std::string_view(p, key_len);
    p += key_len;

    if (static_cast<size_t>(end - p) < sizeof(uint8_t) + sizeof(uint64_t)) { return false; }

    const auto type = static_cast<EntryType>(static_cast<uint8_t>(*p));
    if (!is_valid_entry_type(type)) { return false; }
    entry->type = type;
    ++p;

    entry->timestamp = decode_fixed_64(p);
    p += sizeof(uint64_t);

    p = get_varint_64_ptr(p, end, &entry->data_block_offset);
    if (p == nullptr) { return false; }

    p = get_varint_64_ptr(p, end, &entry->data_block_size);
    if (p == nullptr) { return false; }

    p = get_varint_32_ptr(p, end, &entry->data_slot_index);
    if (p == nullptr) { return false; }

    return p == end;
}

size_t encoded_entry_size(std::string_view key, uint64_t data_block_offset, uint64_t data_block_size,
                          uint32_t data_slot_index) {
    return static_cast<size_t>(varint_len(key.size())) + key.size() + sizeof(uint8_t) + sizeof(uint64_t) +
           static_cast<size_t>(varint_len(data_block_offset)) + static_cast<size_t>(varint_len(data_block_size)) +
           static_cast<size_t>(varint_len(data_slot_index));
}

} // namespace

bool IndexBlockBuilder::add(std::string_view key, EntryType type, uint64_t timestamp, uint64_t data_block_offset,
                            uint64_t data_block_size, uint32_t data_slot_index) {
    if (finished_ || sealed_) { return false; }
    if (!is_valid_entry_type(type)) { return false; }
    if (key.size() > max_key_size_ || key.size() > std::numeric_limits<uint32_t>::max()) { return false; }
    if (offsets_.size() >= std::numeric_limits<uint32_t>::max()) { return false; }

    const size_t entry_size = encoded_entry_size(key, data_block_offset, data_block_size, data_slot_index);
    const size_t new_count = offsets_.size() + 1;
    const size_t new_entries_size = entries_.size() + entry_size;
    const size_t new_total_size = new_entries_size + (new_count * sizeof(uint32_t)) + kIndexBlockFooterSize;

    if (new_total_size > block_size_) {
        if (!offsets_.empty()) { sealed_ = true; }
        return false;
    }

    const auto entry_offset = static_cast<uint32_t>(entries_.size());
    char prefix[10];
    char *p = encode_varint_32(prefix, static_cast<uint32_t>(key.size()));
    entries_.append(prefix, static_cast<size_t>(p - prefix));
    entries_.append(key.data(), key.size());

    entries_.push_back(static_cast<char>(static_cast<uint8_t>(type)));
    char fixed[sizeof(uint64_t)];
    encode_fixed_64(fixed, timestamp);
    entries_.append(fixed, sizeof(fixed));

    char varint[10];
    p = encode_varint_64(varint, data_block_offset);
    entries_.append(varint, static_cast<size_t>(p - varint));
    p = encode_varint_64(varint, data_block_size);
    entries_.append(varint, static_cast<size_t>(p - varint));
    p = encode_varint_32(varint, data_slot_index);
    entries_.append(varint, static_cast<size_t>(p - varint));

    offsets_.push_back(entry_offset);
    return true;
}

std::string_view IndexBlockBuilder::last_key() const noexcept {
    if (offsets_.empty()) { return std::string_view(); }

    const char *begin = entries_.data() + offsets_.back();
    const char *end = entries_.data() + entries_.size();
    uint32_t key_len = 0;
    const char *key = get_varint_32_ptr(begin, end, &key_len);
    if (key == nullptr) { return std::string_view(); }
    return std::string_view(key, key_len);
}

std::string_view IndexBlockBuilder::finish() {
    if (finished_) { return block_; }

    block_.clear();
    block_.reserve(entries_.size() + offsets_.size() * sizeof(uint32_t) + kIndexBlockFooterSize);
    block_.append(entries_);
    for (uint32_t offset : offsets_) { put_fixed_32(&block_, offset); }
    put_fixed_32(&block_, static_cast<uint32_t>(offsets_.size()));
    const uint32_t crc = mask(value(block_.data(), block_.size()));
    put_fixed_32(&block_, crc);

    finished_ = true;
    sealed_ = true;
    return block_;
}

void IndexBlockBuilder::reset() noexcept {
    entries_.clear();
    block_.clear();
    offsets_.clear();
    sealed_ = false;
    finished_ = false;
}

IndexBlockReader::IndexBlockReader(std::string_view block) : block_(block) {
    if (block_.size() < kIndexBlockFooterSize) { return; }

    const char *data = block_.data();
    const char *crc_pos = data + block_.size() - sizeof(uint32_t);
    const uint32_t stored_crc = decode_fixed_32(crc_pos);
    if (mask(value(data, block_.size() - sizeof(uint32_t))) != stored_crc) { return; }

    slot_count_ = decode_fixed_32(data + block_.size() - kIndexBlockFooterSize);
    const size_t offsets_size = static_cast<size_t>(slot_count_) * sizeof(uint32_t);
    if (offsets_size > block_.size() - kIndexBlockFooterSize) { return; }

    offsets_offset_ = block_.size() - kIndexBlockFooterSize - offsets_size;
    entries_size_ = offsets_offset_;

    if (slot_count_ == 0) {
        if (entries_size_ != 0) { return; }
        valid_ = true;
        return;
    }

    uint32_t previous_offset = 0;
    for (size_t i = 0; i < slot_count_; ++i) {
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
    for (size_t i = 0; i < slot_count_; ++i) {
        const char *begin = data + offset_at(i);
        const char *end = i + 1 < slot_count_ ? data + offset_at(i + 1) : entries_end;
        IndexBlockEntry entry;
        if (!decode_entry(begin, end, &entry)) { return; }
    }

    valid_ = true;
}

uint32_t IndexBlockReader::offset_at(size_t index) const noexcept {
    return decode_fixed_32(block_.data() + offsets_offset_ + (index * sizeof(uint32_t)));
}

size_t IndexBlockReader::lower_bound(std::string_view target, const Comparator &cmp) const {
    if (!valid_) { return 0; }

    Comparator comparator = cmp;
    if (comparator.compare == nullptr) { comparator = new_byte_wise_comparator(); }
    size_t low = 0;
    size_t high = slot_count_;
    while (low < high) {
        const size_t mid = low + (high - low) / 2;
        if (comparator.compare(key(mid), target) < 0) {
            low = mid + 1;
        } else {
            high = mid;
        }
    }
    return low;
}

IndexBlockEntry IndexBlockReader::entry(size_t index) const {
    assert(valid_);
    assert(index < slot_count_);

    const char *begin = block_.data() + offset_at(index);
    const char *end = index + 1 < slot_count_ ? block_.data() + offset_at(index + 1) : block_.data() + entries_size_;
    IndexBlockEntry result;
    const bool decoded = decode_entry(begin, end, &result);
    assert(decoded);
    (void)decoded;
    return result;
}

std::string_view IndexBlockReader::key(size_t index) const {
    assert(valid_);
    assert(index < slot_count_);

    const char *begin = block_.data() + offset_at(index);
    const char *end = block_.data() + entries_size_;
    uint32_t key_len = 0;
    const char *key_data = get_varint_32_ptr(begin, end, &key_len);
    if (key_data == nullptr) { return std::string_view(); }
    return std::string_view(key_data, key_len);
}

namespace {

class IndexBlockIter final : public Iterator {
  public:
    IndexBlockIter(const IndexBlockReader &reader, Comparator comparator)
        : reader_(reader), comparator_(comparator), index_(reader.size()) {}

    bool valid() const override { return index_ < reader_.size(); }

    void seek_to_first() override {
        index_ = reader_.empty() ? reader_.size() : 0;
        set_current();
    }

    void seek_to_last() override {
        index_ = reader_.empty() ? reader_.size() : reader_.size() - 1;
        set_current();
    }

    void seek(std::string_view target) override {
        index_ = reader_.lower_bound(target, comparator_);
        set_current();
    }

    void next() override {
        assert(valid());
        ++index_;
        set_current();
    }

    void prev() override {
        assert(valid());
        index_ = index_ == 0 ? reader_.size() : index_ - 1;
        set_current();
    }

    std::string_view key() const override {
        assert(valid());
        return key_;
    }

    std::string_view value() const override {
        assert(valid());
        return value_;
    }

    Status status() const override { return Status::ok(); }

  private:
    static constexpr size_t kMaxValueSize = sizeof(uint8_t) + sizeof(uint64_t) + 10 + 10 + 5;

    void set_current() {
        if (!valid()) {
            key_ = std::string_view();
            value_ = std::string_view();
            return;
        }

        const IndexBlockEntry entry = reader_.entry(index_);
        key_ = entry.key;

        char *p = value_buf_;
        *p++ = static_cast<char>(static_cast<uint8_t>(entry.type));
        p = write_fixed_64(p, entry.timestamp);
        p = encode_varint_64(p, entry.data_block_offset);
        p = encode_varint_64(p, entry.data_block_size);
        p = encode_varint_32(p, entry.data_slot_index);
        value_ = std::string_view(value_buf_, static_cast<size_t>(p - value_buf_));
    }

    const IndexBlockReader &reader_;
    Comparator comparator_;
    size_t index_;
    std::string_view key_;
    std::string_view value_;
    char value_buf_[kMaxValueSize]{};
};

} // namespace

Iterator *IndexBlockReader::new_iterator(Comparator comparator) const {
    if (!valid_) { return new_error_iterator(Status::corruption("bad index block contents")); }
    if (empty()) { return new_empty_iterator(); }
    if (comparator.compare == nullptr) { comparator = new_byte_wise_comparator(); }
    return new IndexBlockIter(*this, comparator);
}

} // namespace ANCHORDB_NAMESPACE
