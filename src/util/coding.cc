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

#include "coding.h"
#include "anchordb/anchordb_namespace.h"
#include <cstdint>
#include <cstring>

namespace ANCHORDB_NAMESPACE {

inline uint16_t unaligned_load_16(const char *p) {
    uint16_t result;
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
    std::memcpy(&result, p, sizeof(result));
#else
    const uint8_t *ptr = reinterpret_cast<const uint8_t *>(p);
    result = static_cast<uint16_t>(ptr[0]) | (static_cast<uint16_t>(ptr[1]) << 8);
#endif
    return result;
}

inline uint32_t unaligned_load_32(const char *p) {
    uint32_t result;
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
    std::memcpy(&result, p, sizeof(result));
#else
    const uint8_t *ptr = reinterpret_cast<const uint8_t *>(p);
    result = static_cast<uint32_t>(ptr[0]) | (static_cast<uint32_t>(ptr[1]) << 8) |
             (static_cast<uint32_t>(ptr[2]) << 16) | (static_cast<uint32_t>(ptr[3]) << 24);
#endif
    return result;
}

inline uint64_t unaligned_load_64(const char *p) {
    uint64_t result;
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
    std::memcpy(&result, p, sizeof(result));
#else
    const uint8_t *ptr = reinterpret_cast<const uint8_t *>(p);
    result = static_cast<uint64_t>(ptr[0]) | (static_cast<uint64_t>(ptr[1]) << 8) |
             (static_cast<uint64_t>(ptr[2]) << 16) | (static_cast<uint64_t>(ptr[3]) << 24) |
             (static_cast<uint64_t>(ptr[4]) << 32) | (static_cast<uint64_t>(ptr[5]) << 40) |
             (static_cast<uint64_t>(ptr[6]) << 48) | (static_cast<uint64_t>(ptr[7]) << 56);
#endif
    return result;
}

inline void unaligned_store_16(char *p, uint16_t v) {
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
    std::memcpy(p, &v, sizeof(v));
#else
    uint8_t *ptr = reinterpret_cast<uint8_t *>(p);
    ptr[0] = static_cast<uint8_t>(v);
    ptr[1] = static_cast<uint8_t>(v >> 8);
#endif
}

inline void unaligned_store_32(char *p, uint32_t v) {
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
    std::memcpy(p, &v, sizeof(v));
#else
    uint8_t *ptr = reinterpret_cast<uint8_t *>(p);
    ptr[0] = static_cast<uint8_t>(v);
    ptr[1] = static_cast<uint8_t>(v >> 8);
    ptr[2] = static_cast<uint8_t>(v >> 16);
    ptr[3] = static_cast<uint8_t>(v >> 24);
#endif
}

inline void unaligned_store_64(char *p, uint64_t v) {
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
    std::memcpy(p, &v, sizeof(v));
#else
    uint8_t *ptr = reinterpret_cast<uint8_t *>(p);
    ptr[0] = static_cast<uint8_t>(v);
    ptr[1] = static_cast<uint8_t>(v >> 8);
    ptr[2] = static_cast<uint8_t>(v >> 16);
    ptr[3] = static_cast<uint8_t>(v >> 24);
    ptr[4] = static_cast<uint8_t>(v >> 32);
    ptr[5] = static_cast<uint8_t>(v >> 40);
    ptr[6] = static_cast<uint8_t>(v >> 48);
    ptr[7] = static_cast<uint8_t>(v >> 56);
#endif
}

void encode_fixed_16(char *dst, uint16_t value) { unaligned_store_16(dst, value); }
void encode_fixed_32(char *dst, uint32_t value) { unaligned_store_32(dst, value); }
void encode_fixed_64(char *dst, uint64_t value) { unaligned_store_64(dst, value); }

char *write_fixed_16(char *dst, uint16_t value) {
    encode_fixed_16(dst, value);
    return dst + sizeof(value);
}
char *write_fixed_32(char *dst, uint32_t value) {
    encode_fixed_32(dst, value);
    return dst + sizeof(value);
}
char *write_fixed_64(char *dst, uint64_t value) {
    encode_fixed_64(dst, value);
    return dst + sizeof(value);
}

uint16_t decode_fixed_16(const char *p) { return unaligned_load_16(p); }
uint32_t decode_fixed_32(const char *p) { return unaligned_load_32(p); }
uint64_t decode_fixed_64(const char *p) { return unaligned_load_64(p); }

uint16_t read_fixed_16(const char *&ptr) {
    uint16_t result = decode_fixed_16(ptr);
    ptr += sizeof(result);
    return result;
}

uint32_t read_fixed_32(const char *&ptr) {
    uint32_t result = decode_fixed_32(ptr);
    ptr += sizeof(result);
    return result;
}

uint64_t read_fixed_64(const char *&ptr) {
    uint64_t result = decode_fixed_64(ptr);
    ptr += sizeof(result);
    return result;
}

void put_fixed_16(std::string *dst, uint16_t value) {
    char buf[sizeof(value)];
    encode_fixed_16(buf, value);
    dst->append(buf, sizeof(buf));
}

void put_fixed_32(std::string *dst, uint32_t value) {
    char buf[sizeof(value)];
    encode_fixed_32(buf, value);
    dst->append(buf, sizeof(buf));
}

void put_fixed_64(std::string *dst, uint64_t value) {
    char buf[sizeof(value)];
    encode_fixed_64(buf, value);
    dst->append(buf, sizeof(buf));
}

char *encode_varint_32(char *dst, uint32_t v) {
    uint8_t *ptr = reinterpret_cast<uint8_t *>(dst);
    static const int B = 128;
    if (v < (1 << 7)) {
        *(ptr++) = v;
    } else if (v < (1 << 14)) {
        *(ptr++) = v | B;
        *(ptr++) = v >> 7;
    } else if (v < (1 << 21)) {
        *(ptr++) = v | B;
        *(ptr++) = (v >> 7) | B;
        *(ptr++) = v >> 14;
    } else if (v < (1 << 28)) {
        *(ptr++) = v | B;
        *(ptr++) = (v >> 7) | B;
        *(ptr++) = (v >> 14) | B;
        *(ptr++) = v >> 21;
    } else {
        *(ptr++) = v | B;
        *(ptr++) = (v >> 7) | B;
        *(ptr++) = (v >> 14) | B;
        *(ptr++) = (v >> 21) | B;
        *(ptr++) = v >> 28;
    }
    return reinterpret_cast<char *>(ptr);
}

char *encode_varint_64(char *dst, uint64_t v) {
    uint8_t *ptr = reinterpret_cast<uint8_t *>(dst);
    static const uint8_t B = 128;

    if (v < (1ull << 7)) {
        ptr[0] = static_cast<uint8_t>(v);
        return reinterpret_cast<char *>(ptr + 1);
    }
    if (v < (1ull << 14)) {
        ptr[0] = static_cast<uint8_t>(v | B);
        ptr[1] = static_cast<uint8_t>(v >> 7);
        return reinterpret_cast<char *>(ptr + 2);
    }
    if (v < (1ull << 21)) {
        ptr[0] = static_cast<uint8_t>(v | B);
        ptr[1] = static_cast<uint8_t>((v >> 7) | B);
        ptr[2] = static_cast<uint8_t>(v >> 14);
        return reinterpret_cast<char *>(ptr + 3);
    }
    if (v < (1ull << 28)) {
        ptr[0] = static_cast<uint8_t>(v | B);
        ptr[1] = static_cast<uint8_t>((v >> 7) | B);
        ptr[2] = static_cast<uint8_t>((v >> 14) | B);
        ptr[3] = static_cast<uint8_t>(v >> 21);
        return reinterpret_cast<char *>(ptr + 4);
    }
    if (v < (1ull << 35)) {
        ptr[0] = static_cast<uint8_t>(v | B);
        ptr[1] = static_cast<uint8_t>((v >> 7) | B);
        ptr[2] = static_cast<uint8_t>((v >> 14) | B);
        ptr[3] = static_cast<uint8_t>((v >> 21) | B);
        ptr[4] = static_cast<uint8_t>(v >> 28);
        return reinterpret_cast<char *>(ptr + 5);
    }
    if (v < (1ull << 42)) {
        ptr[0] = static_cast<uint8_t>(v | B);
        ptr[1] = static_cast<uint8_t>((v >> 7) | B);
        ptr[2] = static_cast<uint8_t>((v >> 14) | B);
        ptr[3] = static_cast<uint8_t>((v >> 21) | B);
        ptr[4] = static_cast<uint8_t>((v >> 28) | B);
        ptr[5] = static_cast<uint8_t>(v >> 35);
        return reinterpret_cast<char *>(ptr + 6);
    }
    if (v < (1ull << 49)) {
        ptr[0] = static_cast<uint8_t>(v | B);
        ptr[1] = static_cast<uint8_t>((v >> 7) | B);
        ptr[2] = static_cast<uint8_t>((v >> 14) | B);
        ptr[3] = static_cast<uint8_t>((v >> 21) | B);
        ptr[4] = static_cast<uint8_t>((v >> 28) | B);
        ptr[5] = static_cast<uint8_t>((v >> 35) | B);
        ptr[6] = static_cast<uint8_t>(v >> 42);
        return reinterpret_cast<char *>(ptr + 7);
    }
    if (v < (1ull << 56)) {
        ptr[0] = static_cast<uint8_t>(v | B);
        ptr[1] = static_cast<uint8_t>((v >> 7) | B);
        ptr[2] = static_cast<uint8_t>((v >> 14) | B);
        ptr[3] = static_cast<uint8_t>((v >> 21) | B);
        ptr[4] = static_cast<uint8_t>((v >> 28) | B);
        ptr[5] = static_cast<uint8_t>((v >> 35) | B);
        ptr[6] = static_cast<uint8_t>((v >> 42) | B);
        ptr[7] = static_cast<uint8_t>(v >> 49);
        return reinterpret_cast<char *>(ptr + 8);
    }
    if (v < (1ull << 63)) {
        ptr[0] = static_cast<uint8_t>(v | B);
        ptr[1] = static_cast<uint8_t>((v >> 7) | B);
        ptr[2] = static_cast<uint8_t>((v >> 14) | B);
        ptr[3] = static_cast<uint8_t>((v >> 21) | B);
        ptr[4] = static_cast<uint8_t>((v >> 28) | B);
        ptr[5] = static_cast<uint8_t>((v >> 35) | B);
        ptr[6] = static_cast<uint8_t>((v >> 42) | B);
        ptr[7] = static_cast<uint8_t>((v >> 49) | B);
        ptr[8] = static_cast<uint8_t>(v >> 56);
        return reinterpret_cast<char *>(ptr + 9);
    }

    ptr[0] = static_cast<uint8_t>(v | B);
    ptr[1] = static_cast<uint8_t>((v >> 7) | B);
    ptr[2] = static_cast<uint8_t>((v >> 14) | B);
    ptr[3] = static_cast<uint8_t>((v >> 21) | B);
    ptr[4] = static_cast<uint8_t>((v >> 28) | B);
    ptr[5] = static_cast<uint8_t>((v >> 35) | B);
    ptr[6] = static_cast<uint8_t>((v >> 42) | B);
    ptr[7] = static_cast<uint8_t>((v >> 49) | B);
    ptr[8] = static_cast<uint8_t>((v >> 56) | B);
    ptr[9] = static_cast<uint8_t>(v >> 63);
    return reinterpret_cast<char *>(ptr + 10);
}

void put_varint_32(std::string *dst, uint32_t value) {
    int size = 5;
    char buf[size];
    char *ptr = encode_varint_32(buf, value);
    dst->append(buf, ptr - buf);
}

void put_varint_64(std::string *dst, uint64_t value) {
    int size = 10;
    char buf[size];
    char *ptr = encode_varint_64(buf, value);
    dst->append(buf, ptr - buf);
}

int varint_len(uint64_t v) {
    int len = 1;
    while (v >= 128) {
        v >>= 7;
        len++;
    }
    return len;
}

const char *get_varint_32_ptr_fallback(const char *p, const char *limit, uint32_t *value) {
    const auto *ptr = reinterpret_cast<const uint8_t *>(p);
    const auto *lim = reinterpret_cast<const uint8_t *>(limit);

    if (ptr >= lim) return nullptr;

    uint32_t b0 = *ptr++;
    uint32_t result = b0 & 0x7f;
    if ((b0 & 0x80) == 0) {
        *value = result;
        return reinterpret_cast<const char *>(ptr);
    }

    if (ptr >= lim) return nullptr;
    uint32_t b1 = *ptr++;
    result |= (b1 & 0x7f) << 7;
    if ((b1 & 0x80) == 0) {
        *value = result;
        return reinterpret_cast<const char *>(ptr);
    }

    if (ptr >= lim) return nullptr;
    uint32_t b2 = *ptr++;
    result |= (b2 & 0x7f) << 14;
    if ((b2 & 0x80) == 0) {
        *value = result;
        return reinterpret_cast<const char *>(ptr);
    }

    if (ptr >= lim) return nullptr;
    uint32_t b3 = *ptr++;
    result |= (b3 & 0x7f) << 21;
    if ((b3 & 0x80) == 0) {
        *value = result;
        return reinterpret_cast<const char *>(ptr);
    }

    if (ptr >= lim) return nullptr;
    uint32_t b4 = *ptr++;
    result |= b4 << 28;
    if ((b4 & 0x80) == 0) {
        *value = result;
        return reinterpret_cast<const char *>(ptr);
    }

    return nullptr;
}

const char *get_varint_64_ptr_fallback(const char *p, const char *limit, uint64_t *value) {
    const auto *ptr = reinterpret_cast<const uint8_t *>(p);
    const auto *lim = reinterpret_cast<const uint8_t *>(limit);

    if (ptr >= lim) return nullptr;

    uint64_t b0 = *ptr++;
    uint64_t result = b0 & 0x7f;
    if ((b0 & 0x80) == 0) {
        *value = result;
        return reinterpret_cast<const char *>(ptr);
    }

    if (ptr >= lim) return nullptr;
    uint64_t b1 = *ptr++;
    result |= (b1 & 0x7f) << 7;
    if ((b1 & 0x80) == 0) {
        *value = result;
        return reinterpret_cast<const char *>(ptr);
    }

    if (ptr >= lim) return nullptr;
    uint64_t b2 = *ptr++;
    result |= (b2 & 0x7f) << 14;
    if ((b2 & 0x80) == 0) {
        *value = result;
        return reinterpret_cast<const char *>(ptr);
    }

    uint32_t shift = 21;
    while (ptr < lim && shift <= 63) {
        uint64_t b = *ptr++;
        result |= (b & 0x7f) << shift;
        if ((b & 0x80) == 0) {
            *value = result;
            return reinterpret_cast<const char *>(ptr);
        }
        shift += 7;
    }

    return nullptr;
}

const char *get_varint_32_ptr(const char *p, const char *limit, uint32_t *value) {
    if (p < limit) {
        uint32_t result = *reinterpret_cast<const uint8_t *>(p);
        if ((result & 0x80) == 0) {
            *value = result;
            return p + 1;
        }
    }
    return get_varint_32_ptr_fallback(p, limit, value);
}

const char *get_varint_64_ptr(const char *p, const char *limit, uint64_t *value) {
    if (p < limit) {
        uint64_t result = *reinterpret_cast<const uint8_t *>(p);
        if ((result & 0x80) == 0) {
            *value = result;
            return p + 1;
        }
    }
    return get_varint_64_ptr_fallback(p, limit, value);
}

bool get_varint_32(std::string_view *input, uint32_t *value) {
    const char *p = input->data();
    const char *limit = p + input->size();
    const char *ptr = get_varint_32_ptr(p, limit, value);
    if (ptr == nullptr) { return false; }
    *input = std::string_view(ptr, limit - ptr);
    return true;
}

bool get_varint_64(std::string_view *input, uint64_t *value) {
    const char *p = input->data();
    const char *limit = p + input->size();
    const char *ptr = get_varint_64_ptr(p, limit, value);
    if (ptr == nullptr) { return false; }
    *input = std::string_view(ptr, limit - ptr);
    return true;
}

} // namespace ANCHORDB_NAMESPACE
