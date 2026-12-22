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

#pragma once

#include "anchordb/anchordb_namespace.h"
#include <cstdint>
#include <string>
#include <string_view>

namespace ANCHORDB_NAMESPACE {

// Fixed-width little-endian encoders.
void encode_fixed_16(char *dst, uint16_t value);
void encode_fixed_32(char *dst, uint32_t value);
void encode_fixed_64(char *dst, uint64_t value);

// Write and advance.
char *write_fixed_16(char *dst, uint16_t value);
char *write_fixed_32(char *dst, uint32_t value);
char *write_fixed_64(char *dst, uint64_t value);

// Decode from ptr and advance.
uint16_t decode_fixed_16(const char *&ptr);
uint32_t decode_fixed_32(const char *&ptr);
uint64_t decode_fixed_64(const char *&ptr);

// Read and advance.
char *read_fixed_16(char *src, uint16_t *value);
char *read_fixed_32(char *src, uint32_t *value);
char *read_fixed_64(char *src, uint64_t *value);

// Varint encoders/decoders.
char *encode_varint_32(char *dst, uint32_t v);
char *encode_varint_64(char *dst, uint64_t v);

void put_fixed_16(std::string *dst, uint16_t value);
void put_fixed_32(std::string *dst, uint32_t value);
void put_fixed_64(std::string *dst, uint64_t value);

void put_varint_32(std::string *dst, uint32_t value);
void put_varint_64(std::string *dst, uint64_t value);

int varint_len(uint64_t v);

const char *get_varint_32_ptr_fallback(const char *p, const char *limit, uint32_t *value);
const char *get_varint_64_ptr_fallback(const char *p, const char *limit, uint64_t *value);

const char *get_varint_32_ptr(const char *p, const char *limit, uint32_t *value);
const char *get_varint_64_ptr(const char *p, const char *limit, uint64_t *value);

bool get_varint_32(std::string_view *input, uint32_t *value);
bool get_varint_64(std::string_view *input, uint64_t *value);

} // namespace ANCHORDB_NAMESPACE
