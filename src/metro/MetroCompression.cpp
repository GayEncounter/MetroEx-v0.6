#include "MetroCompression.h"

#define LZ4_DISABLE_DEPRECATE_WARNINGS
#include "lz4.h"
#include "lz4hc.h"


size_t MetroCompression::DecompressStream(const void* compressedData, const size_t compressedSize, void* uncompressedData, const size_t uncompressedSize) {
    size_t result = 0;

    MemStream stream(compressedData, compressedSize);
    char* dst = rcast<char*>(uncompressedData);

    size_t outCursor = 0;
    while (!stream.Ended()) {
        const size_t blockSize = stream.ReadTyped<uint32_t>();
        const size_t blockUncompressedSize = stream.ReadTyped<uint32_t>();

        const char* src = rcast<const char*>(stream.GetDataAtCursor());

        const int nbRead = LZ4_decompress_fast_withPrefix64k(src, dst + outCursor, scast<int>(blockUncompressedSize));
        const int nbCompressed = scast<int>(blockSize - 8);
        if (nbRead < scast<int>(nbCompressed)) {
            // ooops, error :(
            return 0;
        }

        outCursor += blockUncompressedSize;

        stream.SkipBytes(nbCompressed);
    }

    result = outCursor;

    return result;
}

size_t MetroCompression::DecompressBlob(const void* compressedData, const size_t compressedSize, void* uncompressedData, const size_t uncompressedSize) {
    const int result = LZ4_decompress_safe(rcast<const char*>(compressedData), rcast<char*>(uncompressedData), scast<int>(compressedSize), scast<int>(uncompressedSize));
    return (result > 0 ? scast<size_t>(result) : 0);
}

static inline uint32_t ReadLE32Safe(const uint8_t* ptr, const uint8_t* end) {
    uint32_t v = 0;
    const size_t avail = (ptr < end) ? scast<size_t>(end - ptr) : 0;
    if (avail >= 4) {
        std::memcpy(&v, ptr, 4);
    } else {
        for (size_t i = 0; i < avail; ++i) {
            v |= scast<uint32_t>(ptr[i]) << (i * 8);
        }
    }
    return v;
}

size_t MetroCompression::DecompressStreamLegacyQLZ3(const void* compressedData, const size_t compressedSize, void* uncompressedData, const size_t uncompressedSize) {
    if (!compressedData || !uncompressedData || compressedSize == 0 || uncompressedSize == 0) {
        return 0;
    }

    const uint8_t* src = rcast<const uint8_t*>(compressedData);
    const uint8_t* const srcEnd = src + compressedSize;
    uint8_t* dst = rcast<uint8_t*>(uncompressedData);
    size_t totalOut = 0;

    while (src < srcEnd && totalOut < uncompressedSize) {
        const uint8_t flags = src[0];
        const bool isLong = (flags & 2u) != 0;
        const size_t hdrLen = isLong ? 9u : 3u;
        if (scast<size_t>(srcEnd - src) < hdrLen) {
            return 0;
        }

        uint32_t blockCSize = 0;
        uint32_t blockUSize = 0;
        if (isLong) {
            std::memcpy(&blockCSize, src + 1, 4);
            std::memcpy(&blockUSize, src + 5, 4);
        } else {
            blockCSize = src[1];
            blockUSize = src[2];
        }

        if (blockCSize < hdrLen || scast<size_t>(srcEnd - src) < blockCSize) {
            return 0;
        }
        if (totalOut + blockUSize > uncompressedSize) {
            return 0;
        }

        const uint8_t* const blockEnd = src + blockCSize;
        if ((flags & 1u) == 0) {
            // Uncompressed QLZ block
            if (blockCSize - hdrLen < blockUSize) {
                return 0;
            }
            std::memcpy(dst + totalOut, src + hdrLen, blockUSize);
            totalOut += blockUSize;
            src = blockEnd;
            continue;
        }

        const uint8_t level = (flags >> 2) & 3u;
        if (level != 3u) {
            return 0;
        }

        const uint8_t* sp = src + hdrLen;
        uint8_t* const blockDst = dst + totalOut;
        size_t dp = 0;
        uint32_t cword = 1u;

        while (dp < blockUSize && sp < blockEnd) {
            if (cword == 1u) {
                if (scast<size_t>(blockEnd - sp) < 4u) {
                    return 0;
                }
                std::memcpy(&cword, sp, 4);
                sp += 4;
            }

            if ((cword & 1u) != 0) {
                cword >>= 1;
                const uint32_t fetch = ReadLE32Safe(sp, blockEnd);
                uint32_t offset = 0;
                uint32_t matchLen = 0;
                size_t tokenBytes = 0;

                if ((fetch & 3u) == 0u) {
                    offset = (fetch & 0xFFu) >> 2;
                    matchLen = 3u;
                    tokenBytes = 1u;
                } else if ((fetch & 2u) == 0u) {
                    offset = (fetch & 0xFFFFu) >> 2;
                    matchLen = 3u;
                    tokenBytes = 2u;
                } else if ((fetch & 1u) == 0u) {
                    offset = (fetch & 0xFFFFu) >> 6;
                    matchLen = ((fetch >> 2) & 15u) + 3u;
                    tokenBytes = 2u;
                } else if ((fetch & 127u) != 3u) {
                    offset = (fetch >> 7) & 0x1FFFFu;
                    matchLen = ((fetch >> 2) & 0x1Fu) + 2u;
                    tokenBytes = 3u;
                } else {
                    offset = (fetch >> 15);
                    matchLen = ((fetch >> 7) & 255u) + 3u;
                    tokenBytes = 4u;
                }

                if (scast<size_t>(blockEnd - sp) < tokenBytes) {
                    return 0;
                }
                sp += tokenBytes;

                if (offset == 0u || offset > dp || dp + matchLen > blockUSize) {
                    return 0;
                }

                // Byte-by-byte copy handles overlapping RLE matches correctly
                for (uint32_t i = 0; i < matchLen; ++i) {
                    blockDst[dp] = blockDst[dp - offset];
                    ++dp;
                }
            } else {
                cword >>= 1;
                blockDst[dp++] = *sp++;
            }
        }

        if (dp != blockUSize) {
            return 0;
        }
        totalOut += blockUSize;
        src = blockEnd;
    }

    return totalOut;
}

size_t MetroCompression::CompressStream(const void* data, const size_t dataLength, BytesArray& compressed) {
    const size_t kMaxBlockSize = 0x30000;

    const size_t maxCompressedBlock = scast<size_t>(LZ4_compressBound(scast<int>(kMaxBlockSize)));
    BytesArray temp(maxCompressedBlock);
    char* dst = rcast<char*>(temp.data());

    size_t result = 0, bytesLeft = dataLength;

    MemStream inStream(data, dataLength);
    MemWriteStream outStream;

    while (bytesLeft) {
        const size_t blockSize = std::min<size_t>(kMaxBlockSize, bytesLeft);
        const char* src = rcast<const char*>(inStream.GetDataAtCursor());

        size_t packedSize = 0;

        const int lz4Result = LZ4_compress_HC(src, dst, scast<int>(blockSize), scast<int>(maxCompressedBlock), LZ4HC_CLEVEL_MAX);
        if (lz4Result <= 0) {
            // ooops, error :(
            return 0;
        } else {
            packedSize = scast<size_t>(lz4Result);
        }

        outStream.Write(scast<uint32_t>(packedSize + 8));
        outStream.Write(scast<uint32_t>(blockSize));
        outStream.Write(dst, packedSize);

        bytesLeft -= blockSize;
        result += blockSize;
    }

    outStream.buffer.swap(compressed);

    return result;
}

size_t MetroCompression::CompressBlob(const void* data, const size_t dataLength, BytesArray& compressed) {
    size_t result = 0;

    const size_t maxCompressedBlock = scast<size_t>(LZ4_compressBound(scast<int>(dataLength)));
    compressed.resize(maxCompressedBlock);

    const char* src = rcast<const char*>(data);
    char* dst = rcast<char*>(compressed.data());

    const int lz4Result = LZ4_compress_HC(src, dst, scast<int>(dataLength), scast<int>(maxCompressedBlock), LZ4HC_CLEVEL_MAX);
    if (lz4Result <= 0) {
        compressed.resize(0);
    } else {
        result = scast<size_t>(lz4Result);
        compressed.resize(result);
    }

    return result;
}
