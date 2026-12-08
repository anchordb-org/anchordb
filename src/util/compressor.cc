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

#include <cstddef>
#include <cstdint>
#include <string>

#include "anchordb/compressor.h"
#include "port/port.h" // IWYU pragma: keep
#include "util/coding.h"

#include "anchordb/anchordb_namespace.h"

#if HAS_SNAPPY
    #include <snappy.h>
#endif
#if HAS_ZSTD
    #include <zstd.h>
#endif
#if HAS_LZ4
    #include <lz4frame.h>
#endif
#if HAS_ZLIB
    #include <zlib.h>
#endif

namespace ANCHORDB_NAMESPACE {

namespace {

// Stable on-disk ids.  A codec that is compiled out must not claim an id, so
// the constructors only return these ids when the library is available.
inline constexpr uint32_t kSnappyCompressorId = 0x1001;
inline constexpr uint32_t kZstdCompressorId = 0x2001;
inline constexpr uint32_t kLz4CompressorId = 0x3001;
inline constexpr uint32_t kZlibCompressorId = 0x4001;

#if HAS_ZSTD
bool zstd_get_uncompressed_length(const char *input, size_t length, size_t *result) {
    unsigned long long size = ZSTD_getFrameContentSize(input, length);
    if (size == ZSTD_CONTENTSIZE_UNKNOWN || size == ZSTD_CONTENTSIZE_ERROR) { return false; }
    *result = static_cast<size_t>(size);
    return true;
}
#endif // HAS_ZSTD

bool snappy_compress(const char *input, size_t length, std::string *output, int level) {
#if HAS_SNAPPY
    output->resize(snappy::MaxCompressedLength(length));
    size_t outlen = 0;
    snappy::RawCompress(input, length, &(*output)[0], &outlen);
    output->resize(outlen);
    return true;
#else
    (void)input;
    (void)length;
    (void)output;
    (void)level;
    return false;
#endif
}

bool snappy_uncompress(const char *input, size_t length, char *output) {
#if HAS_SNAPPY
    return snappy::RawUncompress(input, length, output);
#else
    (void)input;
    (void)length;
    (void)output;
    return false;
#endif
}

bool get_snappy_uncompressed_length(const char *input, size_t length, size_t *result) {
#if HAS_SNAPPY
    return snappy::GetUncompressedLength(input, length, result);
#else
    (void)input;
    (void)length;
    (void)result;
    return false;
#endif
}

bool zstd_compress(const char *input, size_t length, std::string *output, int level) {
#if HAS_ZSTD
    size_t outlen = ZSTD_compressBound(length);
    output->resize(outlen);

    // Thread-local Zstd compression context (reused across calls on this
    // thread)
    thread_local ZSTD_CCtx *ctx = ZSTD_createCCtx();
    if (ctx == nullptr) { return false; }

    if (ZSTD_isError(ZSTD_CCtx_setParameter(ctx, ZSTD_c_compressionLevel, level))) { return false; }
    outlen = ZSTD_compress2(ctx, &(*output)[0], output->size(), input, length);
    if (ZSTD_isError(outlen)) { return false; }
    output->resize(outlen);
    return true;
#else
    (void)input;
    (void)length;
    (void)output;
    (void)level;
    return false;
#endif
}

bool zstd_uncompress(const char *input, size_t length, char *output) {
#if HAS_ZSTD
    size_t outlen = 0;
    if (!zstd_get_uncompressed_length(input, length, &outlen)) { return false; }

    // Thread-local Zstd decompression context (reused across calls on this
    // thread)
    thread_local ZSTD_DCtx *ctx = ZSTD_createDCtx();
    if (ctx == nullptr) { return false; }

    size_t result = ZSTD_decompressDCtx(ctx, output, outlen, input, length);
    if (ZSTD_isError(result)) { return false; }
    return true;
#else
    (void)input;
    (void)length;
    (void)output;
    return false;
#endif
}

bool get_zstd_uncompressed_length(const char *input, size_t length, size_t *result) {
#if HAS_ZSTD
    return zstd_get_uncompressed_length(input, length, result);
#else
    (void)input;
    (void)length;
    (void)result;
    return false;
#endif
}

#if HAS_LZ4
bool lz4_get_uncompressed_length(const char *input, size_t length, size_t *result) {
    thread_local LZ4F_dctx *ctx = nullptr;
    if (ctx == nullptr) {
        if (LZ4F_isError(LZ4F_createDecompressionContext(&ctx, LZ4F_VERSION))) { return false; }
    }
    LZ4F_frameInfo_t info = LZ4F_INIT_FRAMEINFO;
    size_t src_size = length;
    LZ4F_resetDecompressionContext(ctx);
    size_t ret = LZ4F_getFrameInfo(ctx, &info, input, &src_size);
    if (LZ4F_isError(ret) || info.contentSize == 0) { return false; }
    *result = static_cast<size_t>(info.contentSize);
    return true;
}
#endif // HAS_LZ4

bool lz4_compress(const char *input, size_t length, std::string *output, int level) {
#if HAS_LZ4
    LZ4F_preferences_t prefs = LZ4F_INIT_PREFERENCES;
    prefs.compressionLevel = level;
    prefs.frameInfo.contentSize = length;

    size_t bound = LZ4F_compressFrameBound(length, &prefs);
    output->resize(bound);
    size_t outlen = LZ4F_compressFrame(&(*output)[0], bound, input, length, &prefs);
    if (LZ4F_isError(outlen)) { return false; }
    output->resize(outlen);
    return true;
#else
    (void)input;
    (void)length;
    (void)output;
    (void)level;
    return false;
#endif
}

bool lz4_uncompress(const char *input, size_t length, char *output) {
#if HAS_LZ4
    size_t outlen = 0;
    if (!lz4_get_uncompressed_length(input, length, &outlen)) { return false; }

    thread_local LZ4F_dctx *ctx = nullptr;
    if (ctx == nullptr) {
        if (LZ4F_isError(LZ4F_createDecompressionContext(&ctx, LZ4F_VERSION))) { return false; }
    }
    size_t dst_size = outlen;
    size_t src_size = length;
    LZ4F_resetDecompressionContext(ctx);
    size_t ret = LZ4F_decompress(ctx, output, &dst_size, input, &src_size, nullptr);
    if (LZ4F_isError(ret) || ret != 0) { return false; }
    return true;
#else
    (void)input;
    (void)length;
    (void)output;
    return false;
#endif
}

bool zlib_get_uncompressed_length(const char *input, size_t length, size_t *result) {
#if HAS_ZLIB
    if (length < sizeof(uint32_t)) { return false; }
    *result = decode_fixed_32(input);
    return true;
#else
    (void)input;
    (void)length;
    (void)result;
    return false;
#endif
}

bool zlib_compress(const char *input, size_t length, std::string *output, int level) {
#if HAS_ZLIB
    uLongf bound = compressBound(static_cast<uLong>(length));
    output->resize(sizeof(uint32_t) + bound);
    encode_fixed_32(&(*output)[0], static_cast<uint32_t>(length));

    uLongf outlen = bound;
    int ret = compress2(reinterpret_cast<Bytef *>(&(*output)[sizeof(uint32_t)]), &outlen,
                        reinterpret_cast<const Bytef *>(input), static_cast<uLong>(length), level);
    if (ret != Z_OK) { return false; }
    output->resize(sizeof(uint32_t) + outlen);
    return true;
#else
    (void)input;
    (void)length;
    (void)output;
    (void)level;
    return false;
#endif
}

bool zlib_uncompress(const char *input, size_t length, char *output) {
#if HAS_ZLIB
    size_t outlen = 0;
    if (!zlib_get_uncompressed_length(input, length, &outlen)) { return false; }
    uLongf dst_len = static_cast<uLongf>(outlen);
    int ret = uncompress(reinterpret_cast<Bytef *>(output), &dst_len,
                         reinterpret_cast<const Bytef *>(input + sizeof(uint32_t)),
                         static_cast<uLong>(length - sizeof(uint32_t)));
    if (ret != Z_OK) { return false; }
    return true;
#else
    (void)input;
    (void)length;
    (void)output;
    return false;
#endif
}

} // namespace

// A codec compiled out of the build must look completely disabled, including a
// zero id, so a table written by it records "uncompressed" and stays readable.
Compressor new_snappy_compressor() {
#if HAS_SNAPPY
    return Compressor{.id = kSnappyCompressorId,
                      .compress = &snappy_compress,
                      .uncompress = &snappy_uncompress,
                      .get_uncompressed_length = &get_snappy_uncompressed_length};
#else
    return Compressor{};
#endif
}

Compressor new_zstd_compressor() {
#if HAS_ZSTD
    return Compressor{.id = kZstdCompressorId,
                      .compress = &zstd_compress,
                      .uncompress = &zstd_uncompress,
                      .get_uncompressed_length = &get_zstd_uncompressed_length};
#else
    return Compressor{};
#endif
}

Compressor new_lz4_compressor() {
#if HAS_LZ4
    return Compressor{.id = kLz4CompressorId,
                      .compress = &lz4_compress,
                      .uncompress = &lz4_uncompress,
                      .get_uncompressed_length = &lz4_get_uncompressed_length};
#else
    return Compressor{};
#endif
}

Compressor new_zlib_compressor() {
#if HAS_ZLIB
    return Compressor{.id = kZlibCompressorId,
                      .compress = &zlib_compress,
                      .uncompress = &zlib_uncompress,
                      .get_uncompressed_length = &zlib_get_uncompressed_length};
#else
    return Compressor{};
#endif
}

Compressor new_compressor(CompressionType type) {
    switch (type) {
    case CompressionType::Snappy: return new_snappy_compressor();
    case CompressionType::Zstd: return new_zstd_compressor();
    case CompressionType::Lz4: return new_lz4_compressor();
    case CompressionType::Zlib: return new_zlib_compressor();
    case CompressionType::None:
    default:
        return Compressor{.id = 0x0, .compress = nullptr, .uncompress = nullptr, .get_uncompressed_length = nullptr};
    }
}

Compressor new_compressor_by_id(uint32_t id) {
    switch (id) {
    case kSnappyCompressorId: return new_snappy_compressor();
    case kZstdCompressorId: return new_zstd_compressor();
    case kLz4CompressorId: return new_lz4_compressor();
    case kZlibCompressorId: return new_zlib_compressor();
    default:
        return Compressor{.id = 0x0, .compress = nullptr, .uncompress = nullptr, .get_uncompressed_length = nullptr};
    }
}

} // namespace ANCHORDB_NAMESPACE
