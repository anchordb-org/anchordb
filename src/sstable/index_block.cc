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
#include "anchordb/comparator.h"
#include "db/db_format.h"
#include "util/coding.h"
#include "util/crc32.h"
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace ANCHORDB_NAMESPACE {

namespace {

uint16_t load_fixed_16(const char *p) { return decode_fixed_16(p); }
uint32_t load_fixed_32(const char *p) { return decode_fixed_32(p); }
uint64_t load_fixed_64(const char *p) { return decode_fixed_64(p); }

} // namespace

bool IndexBlockBuilder::add(std::string_view key, IndexValueHandle handle, uint64_t timestamp) {
    assert(!finished_);

    if (handle.type() != EntryType::Inline && handle.type() != EntryType::Tombstone &&
        handle.type() != EntryType::Blob) {
        return false;
    }

    const size_t payload_size = sizeof(uint16_t) + key.size() + sizeof(uint64_t);
    if (finished_ || sealed_ || key.size() > max_key_size() || payload_size > block_size_) { return false; }

    const size_t forward_end = kIndexBlockHeaderSize + static_cast<size_t>(slot_count_) * kIndexSlotSize;
    const size_t required = kIndexSlotSize + payload_size;
    const size_t available = free_space_boundary_ - forward_end;

    if (required > available) {
        write_header();
        sealed_ = true;
        return false;
    }

    const size_t new_boundary = free_space_boundary_ - payload_size;
    if (new_boundary > UINT16_MAX) {
        write_header();
        sealed_ = true;
        return false;
    }

    char *payload = buffer_ + new_boundary;
    encode_fixed_16(payload, static_cast<uint16_t>(key.size()));
    payload += sizeof(uint16_t);
    std::memcpy(payload, key.data(), key.size());
    payload += key.size();
    encode_fixed_64(payload, timestamp);
    free_space_boundary_ = new_boundary;
    last_entry_offset_ = static_cast<int>(new_boundary);

    char *slot = buffer_ + forward_end;
    encode_fixed_16(slot, static_cast<uint16_t>(new_boundary)); // key_local_offset
    slot[2] = static_cast<char>(static_cast<uint8_t>(handle.type()));
    if (handle.type() == EntryType::Inline || handle.type() == EntryType::Tombstone) {
        encode_fixed_32(slot + 3, handle.block_size());
        encode_fixed_32(slot + 7, handle.entry_offset());
        encode_fixed_64(slot + 11, handle.block_offset());
    } else if (handle.type() == EntryType::Blob) {
        encode_fixed_32(slot + 3, handle.file_id());
        encode_fixed_32(slot + 7, handle.record_size());
        encode_fixed_64(slot + 11, handle.record_offset());
    } else {
        encode_fixed_64(slot + 11, handle.block_offset());
    }

    ++slot_count_;
    return true;
}

IndexBlockReader::IndexBlockReader(std::string_view block, size_t block_size)
    : data_(block.data()), size_(block.size()), block_size_(round_index_block_size(block_size)), slot_count_(0),
      valid_(false) {
    if (size_ < kIndexBlockHeaderSize || size_ != block_size_) { return; }

    uint32_t stored_crc = load_fixed_32(data_);
    if (mask(value(data_ + sizeof(uint32_t), block_size_ - sizeof(uint32_t))) != stored_crc) { return; }

    slot_count_ = load_fixed_32(data_ + sizeof(uint32_t));
    const uint32_t free_space_boundary = load_fixed_32(data_ + 2 * sizeof(uint32_t));

    const size_t slots_end = kIndexBlockHeaderSize + static_cast<size_t>(slot_count_) * kIndexSlotSize;
    if (slots_end > block_size_ || free_space_boundary > block_size_) { return; }

    if (free_space_boundary < slots_end) { return; }

    // Validate every entry so callers can decode without bounds checks.
    for (size_t i = 0; i < slot_count_; ++i) {
        const char *slot = data_ + kIndexBlockHeaderSize + i * kIndexSlotSize;
        const uint16_t key_off = load_fixed_16(slot);

        if (key_off < free_space_boundary || static_cast<size_t>(key_off) + sizeof(uint16_t) > block_size_) { return; }

        const uint8_t type = static_cast<uint8_t>(slot[2]);
        if (type > static_cast<uint8_t>(EntryType::Blob)) { return; }

        const uint16_t key_len = load_fixed_16(data_ + key_off);
        const size_t key_start = static_cast<size_t>(key_off) + sizeof(uint16_t);
        if (key_start + key_len + sizeof(uint64_t) > block_size_) { return; }
    }
    valid_ = true;
}

size_t IndexBlockReader::lower_bound(std::string_view target, const Comparator &cmp) const {
    size_t lo = 0;
    size_t hi = slot_count_;
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        if (cmp.compare(key(mid), target) < 0) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

IndexBlockEntry IndexBlockReader::entry(size_t index) const {
    assert(valid_);
    assert(index < slot_count_);

    const char *slot = data_ + kIndexBlockHeaderSize + index * kIndexSlotSize;
    const uint16_t key_off = load_fixed_16(slot);
    const char *payload = data_ + key_off;
    const uint16_t key_len = load_fixed_16(payload);

    IndexBlockEntry result;
    result.key = std::string_view(payload + sizeof(uint16_t), key_len);
    result.handle = IndexValueHandle::make(static_cast<EntryType>(static_cast<uint8_t>(slot[2])),
                                           load_fixed_32(slot + 3), load_fixed_32(slot + 7), load_fixed_64(slot + 11));
    result.timestamp = load_fixed_64(payload + sizeof(uint16_t) + key_len);
    return result;
}

bool IndexBlockReader::decode_value(std::string_view value, IndexValueHandle *handle, uint64_t *timestamp) {
    if (value.size() != kIndexValueSize) { return false; }

    const char *p = value.data();
    const uint8_t type = static_cast<uint8_t>(p[0]);
    if (type > static_cast<uint8_t>(EntryType::Blob)) { return false; }
    if (handle != nullptr) {
        *handle = IndexValueHandle::make(static_cast<EntryType>(static_cast<uint8_t>(p[0])), load_fixed_32(p + 1),
                                         load_fixed_32(p + 1 + sizeof(uint32_t)),
                                         load_fixed_64(p + 1 + 2 * sizeof(uint32_t)));
    }
    if (timestamp != nullptr) { *timestamp = load_fixed_64(p + 1 + 2 * sizeof(uint32_t) + sizeof(uint64_t)); }
    return true;
}

namespace {

class IndexBlockIter : public Iterator {
  public:
    IndexBlockIter(const IndexBlockReader &reader, Comparator comparator)
        : reader_(reader), comparator_(comparator), index_(reader.size()) {
        set_current();
    }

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
        index_ = (index_ == 0) ? reader_.size() : index_ - 1;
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
    void set_current() {
        if (index_ < reader_.size()) {
            const IndexBlockEntry current = reader_.entry(index_);
            key_ = current.key;
            value_buff_[0] = static_cast<char>(static_cast<uint8_t>(current.handle.type()));
            if (current.handle.type() == EntryType::Inline || current.handle.type() == EntryType::Tombstone) {
                encode_fixed_32(value_buff_ + 1, current.handle.block_size());
                encode_fixed_32(value_buff_ + 1 + sizeof(uint32_t), current.handle.entry_offset());
                encode_fixed_64(value_buff_ + 1 + 2 * sizeof(uint32_t), current.handle.block_offset());
            } else if (current.handle.type() == EntryType::Blob) {
                encode_fixed_32(value_buff_ + 1, current.handle.file_id());
                encode_fixed_32(value_buff_ + 1 + sizeof(uint32_t), current.handle.record_size());
                encode_fixed_64(value_buff_ + 1 + 2 * sizeof(uint32_t), current.handle.record_offset());
            }
            encode_fixed_64(value_buff_ + 1 + 2 * sizeof(uint32_t) + sizeof(uint64_t), current.timestamp);
            value_ = std::string_view(value_buff_, kIndexValueSize);
        } else {
            key_ = std::string_view();
            value_ = std::string_view();
        }
    }

    const IndexBlockReader &reader_;
    const Comparator comparator_;
    size_t index_;
    std::string_view key_;
    std::string_view value_;
    char value_buff_[kIndexValueSize]{};
};

} // namespace

Iterator *IndexBlockReader::new_iterator(Comparator comparator) const {
    if (!valid_) { return new_error_iterator(Status::corruption("bad index block contents")); }
    if (empty()) { return new_empty_iterator(); }
    if (comparator.compare == nullptr) { comparator = new_byte_wise_comparator(); }
    return new IndexBlockIter(*this, comparator);
}

} // namespace ANCHORDB_NAMESPACE
