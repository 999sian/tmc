#include "port_rom_patch.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ARM_CODE_REGION_START 0x000200u
#define ARM_CODE_REGION_END   0x0B0000u

static void SetErr(char* errBuf, size_t errBufSize, const char* fmt, ...) {
    if (!errBuf || errBufSize == 0)
        return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(errBuf, errBufSize, fmt, ap);
    va_end(ap);
}

static uint32_t ReadBE16(const uint8_t* p) {
    return ((uint32_t)p[0] << 8) | (uint32_t)p[1];
}

static uint32_t ReadBE24(const uint8_t* p) {
    return ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | (uint32_t)p[2];
}

static uint32_t ReadBE32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint32_t ReadLE32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint32_t CalcCrc32(const uint8_t* data, size_t len) {
    static uint32_t table[256];
    static bool initialized = false;
    if (!initialized) {
        for (uint32_t i = 0; i < 256u; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            table[i] = c;
        }
        initialized = true;
    }
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc = table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFu;
}

static uint32_t CalcAdler32(const uint8_t* data, size_t len) {
    const uint32_t mod = 65521u;
    uint32_t a = 1u;
    uint32_t b = 0u;
    size_t i = 0;
    while (i < len) {
        /* 5552 bytes max before uint32_t overflow of b with mod-reduced inputs. */
        size_t chunk = len - i;
        if (chunk > 5552u)
            chunk = 5552u;
        for (size_t k = 0; k < chunk; ++k) {
            a += data[i + k];
            b += a;
        }
        a %= mod;
        b %= mod;
        i += chunk;
    }
    return (b << 16) | a;
}

static bool ReadBpsVarint(const uint8_t* buf, size_t len, size_t* pos, uint64_t* out) {
    uint64_t data = 0;
    uint64_t shift = 1;
    for (int iter = 0; iter < 10; ++iter) {
        if (*pos >= len)
            return false;
        uint8_t x = buf[(*pos)++];
        uint64_t add = (uint64_t)(x & 0x7Fu);
        if (add > UINT64_MAX / shift)
            return false;
        uint64_t term = add * shift;
        if (data > UINT64_MAX - term)
            return false;
        data += term;
        if (x & 0x80u) {
            *out = data;
            return true;
        }
        if (shift > (UINT64_MAX >> 7))
            return false;
        shift <<= 7;
        if (data > UINT64_MAX - shift)
            return false;
        data += shift;
    }
    return false;
}

static bool ReadVcdiffVarint(const uint8_t* buf, size_t len, size_t* pos, uint64_t* out) {
    uint64_t v = 0;
    for (int iter = 0; iter < 10; ++iter) {
        if (*pos >= len)
            return false;
        uint8_t b = buf[(*pos)++];
        if (v > (UINT64_MAX >> 7))
            return false;
        v = (v << 7) | (uint64_t)(b & 0x7Fu);
        if ((b & 0x80u) == 0) {
            *out = v;
            return true;
        }
    }
    return false;
}

static bool EnsureOutCapacity(uint8_t** buf, size_t* cap, size_t* curLen, size_t needed, size_t maxOutLen,
                              char* errBuf, size_t errBufSize) {
    if (needed > maxOutLen) {
        SetErr(errBuf, errBufSize, "Patched ROM size %zu exceeds maximum supported size %zu.", needed, maxOutLen);
        return false;
    }
    if (needed > *cap) {
        size_t newCap = *cap ? *cap : 1024u;
        while (newCap < needed) {
            if (newCap > maxOutLen / 2u) {
                newCap = maxOutLen;
                break;
            }
            newCap *= 2u;
        }
        uint8_t* grown = (uint8_t*)realloc(*buf, newCap);
        if (!grown) {
            SetErr(errBuf, errBufSize, "Out of memory growing patched ROM buffer to %zu bytes.", newCap);
            return false;
        }
        *buf = grown;
        *cap = newCap;
    }
    if (needed > *curLen) {
        memset(*buf + *curLen, 0, needed - *curLen);
        *curLen = needed;
    }
    return true;
}

static bool EndsWithCaseInsensitive(const char* s, const char* suffix) {
    size_t slen = strlen(s);
    size_t xlen = strlen(suffix);
    if (slen < xlen)
        return false;
    const char* p = s + (slen - xlen);
    for (size_t i = 0; i < xlen; ++i) {
        if (tolower((unsigned char)p[i]) != tolower((unsigned char)suffix[i]))
            return false;
    }
    return true;
}

PortRomPatchFormat Port_RomPatch_DetectFormat(const uint8_t* patch, size_t patchLen) {
    if (!patch || patchLen < 4u)
        return PORT_ROM_PATCH_UNKNOWN;
    if (patchLen >= 5u && memcmp(patch, "PATCH", 5) == 0)
        return PORT_ROM_PATCH_IPS;
    if (patchLen >= 5u && memcmp(patch, "IPS32", 5) == 0)
        return PORT_ROM_PATCH_IPS32;
    if (memcmp(patch, "BPS1", 4) == 0)
        return PORT_ROM_PATCH_BPS;
    if (memcmp(patch, "UPS1", 4) == 0)
        return PORT_ROM_PATCH_UPS;
    if (patch[0] == 0xD6u && patch[1] == 0xC3u && patch[2] == 0xC4u && patch[3] == 0x00u)
        return PORT_ROM_PATCH_VCDIFF;
    return PORT_ROM_PATCH_UNKNOWN;
}

const char* Port_RomPatch_FormatName(PortRomPatchFormat fmt) {
    switch (fmt) {
        case PORT_ROM_PATCH_IPS:
            return "IPS";
        case PORT_ROM_PATCH_IPS32:
            return "IPS32";
        case PORT_ROM_PATCH_BPS:
            return "BPS";
        case PORT_ROM_PATCH_UPS:
            return "UPS";
        case PORT_ROM_PATCH_VCDIFF:
            return "VCDIFF/xdelta3";
        case PORT_ROM_PATCH_UNKNOWN:
        default:
            return "unknown";
    }
}

bool Port_RomPatch_HasPatchExtension(const char* path) {
    if (!path || !path[0])
        return false;
    return EndsWithCaseInsensitive(path, ".ips") || EndsWithCaseInsensitive(path, ".bps") ||
           EndsWithCaseInsensitive(path, ".ups") || EndsWithCaseInsensitive(path, ".xdelta") ||
           EndsWithCaseInsensitive(path, ".xdelta3") || EndsWithCaseInsensitive(path, ".delta") ||
           EndsWithCaseInsensitive(path, ".vcdiff");
}

static bool ApplyIpsCommon(const uint8_t* src, size_t srcLen, const uint8_t* patch, size_t patchLen, size_t maxOutLen,
                           bool isIps32, uint8_t** outBuf, size_t* outLen, char* errBuf, size_t errBufSize) {
    if (srcLen > maxOutLen) {
        SetErr(errBuf, errBufSize, "Source ROM size %zu exceeds maximum supported size %zu.", srcLen, maxOutLen);
        return false;
    }
    const size_t headerLen = 5u;
    const size_t offBytes = isIps32 ? 4u : 3u;
    const uint32_t eofSentinel = isIps32 ? 0x45454F46u : 0x454F46u; /* "EEOF" / "EOF" */

    size_t cap = srcLen > 0 ? srcLen : 1024u;
    uint8_t* buf = (uint8_t*)malloc(cap);
    if (!buf) {
        SetErr(errBuf, errBufSize, "Out of memory allocating %zu bytes for patched ROM.", cap);
        return false;
    }
    if (srcLen > 0)
        memcpy(buf, src, srcLen);
    size_t curLen = srcLen;

    size_t pos = headerLen;
    bool sawEof = false;
    while (pos < patchLen) {
        if (patchLen - pos < offBytes) {
            free(buf);
            SetErr(errBuf, errBufSize, "%s patch truncated while reading hunk offset.", isIps32 ? "IPS32" : "IPS");
            return false;
        }
        uint32_t offset = isIps32 ? ReadBE32(patch + pos) : ReadBE24(patch + pos);
        pos += offBytes;
        if (offset == eofSentinel) {
            sawEof = true;
            if (!isIps32 && patchLen - pos == 3u) {
                uint32_t truncSize = ReadBE24(patch + pos);
                if ((size_t)truncSize > maxOutLen) {
                    free(buf);
                    SetErr(errBuf, errBufSize, "IPS truncation size %u exceeds maximum %zu.", truncSize, maxOutLen);
                    return false;
                }
                if (truncSize < curLen) {
                    curLen = (size_t)truncSize;
                } else if (truncSize > curLen) {
                    if (!EnsureOutCapacity(&buf, &cap, &curLen, (size_t)truncSize, maxOutLen, errBuf, errBufSize)) {
                        free(buf);
                        return false;
                    }
                }
            }
            break;
        }
        if (patchLen - pos < 2u) {
            free(buf);
            SetErr(errBuf, errBufSize, "%s patch truncated while reading hunk length.", isIps32 ? "IPS32" : "IPS");
            return false;
        }
        uint32_t len = ReadBE16(patch + pos);
        pos += 2u;
        if (len == 0) {
            if (patchLen - pos < 3u) {
                free(buf);
                SetErr(errBuf, errBufSize, "%s patch truncated inside RLE hunk.", isIps32 ? "IPS32" : "IPS");
                return false;
            }
            uint32_t rleLen = ReadBE16(patch + pos);
            uint8_t fill = patch[pos + 2u];
            pos += 3u;
            if ((size_t)offset > maxOutLen || (size_t)rleLen > maxOutLen - (size_t)offset) {
                free(buf);
                SetErr(errBuf, errBufSize, "%s RLE hunk exceeds maximum ROM size %zu.", isIps32 ? "IPS32" : "IPS",
                       maxOutLen);
                return false;
            }
            size_t endOff = (size_t)offset + (size_t)rleLen;
            if (!EnsureOutCapacity(&buf, &cap, &curLen, endOff, maxOutLen, errBuf, errBufSize)) {
                free(buf);
                return false;
            }
            memset(buf + offset, fill, rleLen);
        } else {
            if (patchLen - pos < (size_t)len) {
                free(buf);
                SetErr(errBuf, errBufSize, "%s patch truncated inside data hunk.", isIps32 ? "IPS32" : "IPS");
                return false;
            }
            if ((size_t)offset > maxOutLen || (size_t)len > maxOutLen - (size_t)offset) {
                free(buf);
                SetErr(errBuf, errBufSize, "%s data hunk exceeds maximum ROM size %zu.", isIps32 ? "IPS32" : "IPS",
                       maxOutLen);
                return false;
            }
            size_t endOff = (size_t)offset + (size_t)len;
            if (!EnsureOutCapacity(&buf, &cap, &curLen, endOff, maxOutLen, errBuf, errBufSize)) {
                free(buf);
                return false;
            }
            memcpy(buf + offset, patch + pos, len);
            pos += len;
        }
    }

    if (!sawEof) {
        free(buf);
        SetErr(errBuf, errBufSize, "%s patch is missing its %s terminator.", isIps32 ? "IPS32" : "IPS",
               isIps32 ? "EEOF" : "EOF");
        return false;
    }

    *outBuf = buf;
    *outLen = curLen;
    return true;
}

static bool ApplyBps(const uint8_t* src, size_t srcLen, const uint8_t* patch, size_t patchLen, size_t maxOutLen,
                     uint8_t** outBuf, size_t* outLen, char* errBuf, size_t errBufSize) {
    if (patchLen < 16u) {
        SetErr(errBuf, errBufSize, "BPS patch is too small (%zu bytes).", patchLen);
        return false;
    }
    const size_t bodyEnd = patchLen - 12u;
    const uint32_t expectedSrcCrc = ReadLE32(patch + bodyEnd);
    const uint32_t expectedTgtCrc = ReadLE32(patch + bodyEnd + 4u);
    const uint32_t expectedPatchCrc = ReadLE32(patch + bodyEnd + 8u);
    const uint32_t actualPatchCrc = CalcCrc32(patch, patchLen - 4u);
    if (actualPatchCrc != expectedPatchCrc) {
        SetErr(errBuf, errBufSize, "BPS patch CRC32 mismatch — file may be corrupt.");
        return false;
    }
    const uint32_t actualSrcCrc = CalcCrc32(src, srcLen);
    if (actualSrcCrc != expectedSrcCrc) {
        SetErr(errBuf, errBufSize, "BPS source CRC32 mismatch — patch does not match this base ROM.");
        return false;
    }

    size_t pos = 4u;
    uint64_t srcSize = 0, tgtSize = 0, metaSize = 0;
    if (!ReadBpsVarint(patch, bodyEnd, &pos, &srcSize) || !ReadBpsVarint(patch, bodyEnd, &pos, &tgtSize) ||
        !ReadBpsVarint(patch, bodyEnd, &pos, &metaSize)) {
        SetErr(errBuf, errBufSize, "BPS header is truncated or malformed.");
        return false;
    }
    if (srcSize != (uint64_t)srcLen) {
        SetErr(errBuf, errBufSize, "BPS source size mismatch (expected %llu, got %zu).", (unsigned long long)srcSize,
               srcLen);
        return false;
    }
    if (tgtSize > (uint64_t)maxOutLen) {
        SetErr(errBuf, errBufSize, "BPS target size %llu exceeds maximum supported size %zu.",
               (unsigned long long)tgtSize, maxOutLen);
        return false;
    }
    if (metaSize > (uint64_t)(bodyEnd - pos)) {
        SetErr(errBuf, errBufSize, "BPS metadata extends past end of patch.");
        return false;
    }
    pos += (size_t)metaSize;

    size_t outSize = (size_t)tgtSize;
    uint8_t* out = (uint8_t*)malloc(outSize > 0 ? outSize : 1u);
    if (!out) {
        SetErr(errBuf, errBufSize, "Out of memory allocating %zu bytes for BPS target.", outSize);
        return false;
    }

    size_t outPos = 0;
    int64_t srcRel = 0;
    int64_t tgtRel = 0;
    while (pos < bodyEnd) {
        uint64_t cmd = 0;
        if (!ReadBpsVarint(patch, bodyEnd, &pos, &cmd)) {
            free(out);
            SetErr(errBuf, errBufSize, "BPS command stream is truncated or malformed.");
            return false;
        }
        uint64_t action = cmd & 3u;
        uint64_t len64 = (cmd >> 2) + 1u;
        if (len64 > (uint64_t)(outSize - outPos)) {
            free(out);
            SetErr(errBuf, errBufSize, "BPS action writes past target ROM end.");
            return false;
        }
        size_t len = (size_t)len64;
        if (action == 0u) {
            /* SourceRead */
            if (len > srcLen - outPos && outPos <= srcLen) {
                free(out);
                SetErr(errBuf, errBufSize, "BPS SourceRead exceeds source ROM size.");
                return false;
            }
            if (outPos > srcLen) {
                free(out);
                SetErr(errBuf, errBufSize, "BPS SourceRead offset exceeds source ROM size.");
                return false;
            }
            memcpy(out + outPos, src + outPos, len);
            outPos += len;
        } else if (action == 1u) {
            /* TargetRead */
            if (len > bodyEnd - pos) {
                free(out);
                SetErr(errBuf, errBufSize, "BPS TargetRead extends past end of patch.");
                return false;
            }
            memcpy(out + outPos, patch + pos, len);
            pos += len;
            outPos += len;
        } else if (action == 2u) {
            /* SourceCopy */
            uint64_t d = 0;
            if (!ReadBpsVarint(patch, bodyEnd, &pos, &d)) {
                free(out);
                SetErr(errBuf, errBufSize, "BPS SourceCopy offset is truncated.");
                return false;
            }
            int64_t mag = (int64_t)(d >> 1);
            if (d >> 1 > (uint64_t)INT64_MAX) {
                free(out);
                SetErr(errBuf, errBufSize, "BPS SourceCopy offset overflow.");
                return false;
            }
            srcRel += (d & 1u) ? -mag : mag;
            if (srcRel < 0 || (uint64_t)srcRel > (uint64_t)srcLen || len > srcLen - (size_t)srcRel) {
                free(out);
                SetErr(errBuf, errBufSize, "BPS SourceCopy reads out of bounds.");
                return false;
            }
            memcpy(out + outPos, src + (size_t)srcRel, len);
            srcRel += (int64_t)len;
            outPos += len;
        } else {
            /* TargetCopy */
            uint64_t d = 0;
            if (!ReadBpsVarint(patch, bodyEnd, &pos, &d)) {
                free(out);
                SetErr(errBuf, errBufSize, "BPS TargetCopy offset is truncated.");
                return false;
            }
            int64_t mag = (int64_t)(d >> 1);
            if (d >> 1 > (uint64_t)INT64_MAX) {
                free(out);
                SetErr(errBuf, errBufSize, "BPS TargetCopy offset overflow.");
                return false;
            }
            tgtRel += (d & 1u) ? -mag : mag;
            if (tgtRel < 0 || (uint64_t)tgtRel >= (uint64_t)outPos) {
                free(out);
                SetErr(errBuf, errBufSize, "BPS TargetCopy reads out of bounds.");
                return false;
            }
            /* Byte-by-byte copy preserves overlapping run-length behavior. */
            for (size_t k = 0; k < len; ++k) {
                out[outPos++] = out[(size_t)tgtRel++];
            }
        }
    }

    if (outPos != outSize) {
        free(out);
        SetErr(errBuf, errBufSize, "BPS output size mismatch (got %zu, expected %zu).", outPos, outSize);
        return false;
    }
    const uint32_t actualTgtCrc = CalcCrc32(out, outSize);
    if (actualTgtCrc != expectedTgtCrc) {
        free(out);
        SetErr(errBuf, errBufSize, "BPS target CRC32 mismatch — patch application failed verification.");
        return false;
    }

    *outBuf = out;
    *outLen = outSize;
    return true;
}

static bool ApplyUps(const uint8_t* src, size_t srcLen, const uint8_t* patch, size_t patchLen, size_t maxOutLen,
                     uint8_t** outBuf, size_t* outLen, char* errBuf, size_t errBufSize) {
    if (patchLen < 16u) {
        SetErr(errBuf, errBufSize, "UPS patch is too small (%zu bytes).", patchLen);
        return false;
    }
    const size_t bodyEnd = patchLen - 12u;
    const uint32_t expectedSrcCrc = ReadLE32(patch + bodyEnd);
    const uint32_t expectedTgtCrc = ReadLE32(patch + bodyEnd + 4u);
    const uint32_t expectedPatchCrc = ReadLE32(patch + bodyEnd + 8u);
    const uint32_t actualPatchCrc = CalcCrc32(patch, patchLen - 4u);
    if (actualPatchCrc != expectedPatchCrc) {
        SetErr(errBuf, errBufSize, "UPS patch CRC32 mismatch — file may be corrupt.");
        return false;
    }
    const uint32_t actualSrcCrc = CalcCrc32(src, srcLen);
    if (actualSrcCrc != expectedSrcCrc) {
        SetErr(errBuf, errBufSize, "UPS source CRC32 mismatch — patch does not match this base ROM.");
        return false;
    }

    size_t pos = 4u;
    uint64_t srcSize = 0, tgtSize = 0;
    if (!ReadBpsVarint(patch, bodyEnd, &pos, &srcSize) || !ReadBpsVarint(patch, bodyEnd, &pos, &tgtSize)) {
        SetErr(errBuf, errBufSize, "UPS header is truncated or malformed.");
        return false;
    }
    if (srcSize != (uint64_t)srcLen) {
        SetErr(errBuf, errBufSize, "UPS source size mismatch (expected %llu, got %zu).", (unsigned long long)srcSize,
               srcLen);
        return false;
    }
    if (tgtSize > (uint64_t)maxOutLen) {
        SetErr(errBuf, errBufSize, "UPS target size %llu exceeds maximum supported size %zu.",
               (unsigned long long)tgtSize, maxOutLen);
        return false;
    }

    size_t outSize = (size_t)tgtSize;
    uint8_t* out = (uint8_t*)calloc(outSize > 0 ? outSize : 1u, 1u);
    if (!out) {
        SetErr(errBuf, errBufSize, "Out of memory allocating %zu bytes for UPS target.", outSize);
        return false;
    }
    size_t copyLen = srcLen < outSize ? srcLen : outSize;
    if (copyLen > 0)
        memcpy(out, src, copyLen);

    size_t off = 0;
    while (pos < bodyEnd) {
        uint64_t skip = 0;
        if (!ReadBpsVarint(patch, bodyEnd, &pos, &skip)) {
            free(out);
            SetErr(errBuf, errBufSize, "UPS hunk offset is truncated.");
            return false;
        }
        if (skip > (uint64_t)(outSize - off)) {
            free(out);
            SetErr(errBuf, errBufSize, "UPS hunk offset exceeds target ROM size.");
            return false;
        }
        off += (size_t)skip;
        bool sawZero = false;
        while (pos < bodyEnd) {
            uint8_t x = patch[pos++];
            if (x == 0u) {
                sawZero = true;
                if (off < outSize)
                    off++;
                break;
            }
            if (off >= outSize) {
                free(out);
                SetErr(errBuf, errBufSize, "UPS hunk XOR data writes past target ROM end.");
                return false;
            }
            out[off++] ^= x;
        }
        if (!sawZero) {
            free(out);
            SetErr(errBuf, errBufSize, "UPS hunk is missing terminating zero byte.");
            return false;
        }
    }

    const uint32_t actualTgtCrc = CalcCrc32(out, outSize);
    if (actualTgtCrc != expectedTgtCrc) {
        free(out);
        SetErr(errBuf, errBufSize, "UPS target CRC32 mismatch — patch application failed verification.");
        return false;
    }

    *outBuf = out;
    *outLen = outSize;
    return true;
}

typedef struct {
    uint8_t type; /* 0=NOOP, 1=ADD, 2=RUN, 3=COPY */
    uint8_t size;
    uint8_t mode;
} VcdiffInst;

typedef struct {
    VcdiffInst first;
    VcdiffInst second;
} VcdiffCodeEntry;

static const VcdiffCodeEntry* GetDefaultVcdiffTable(void) {
    static VcdiffCodeEntry table[256];
    static bool initialized = false;
    if (initialized)
        return table;

    size_t idx = 0;
    table[idx].first = (VcdiffInst){ 2, 0, 0 };
    table[idx].second = (VcdiffInst){ 0, 0, 0 };
    idx++;
    for (uint8_t s = 0; s < 18u; ++s) {
        table[idx].first = (VcdiffInst){ 1, s, 0 };
        table[idx].second = (VcdiffInst){ 0, 0, 0 };
        idx++;
    }
    for (uint8_t m = 0; m < 9u; ++m) {
        table[idx].first = (VcdiffInst){ 3, 0, m };
        table[idx].second = (VcdiffInst){ 0, 0, 0 };
        idx++;
        for (uint8_t s = 4u; s <= 18u; ++s) {
            table[idx].first = (VcdiffInst){ 3, s, m };
            table[idx].second = (VcdiffInst){ 0, 0, 0 };
            idx++;
        }
    }
    for (uint8_t m = 0; m < 6u; ++m) {
        for (uint8_t a = 1u; a <= 4u; ++a) {
            for (uint8_t c = 4u; c <= 6u; ++c) {
                table[idx].first = (VcdiffInst){ 1, a, 0 };
                table[idx].second = (VcdiffInst){ 3, c, m };
                idx++;
            }
        }
    }
    for (uint8_t m = 6u; m < 9u; ++m) {
        for (uint8_t a = 1u; a <= 4u; ++a) {
            table[idx].first = (VcdiffInst){ 1, a, 0 };
            table[idx].second = (VcdiffInst){ 3, 4u, m };
            idx++;
        }
    }
    for (uint8_t m = 0; m < 9u; ++m) {
        table[idx].first = (VcdiffInst){ 3, 4u, m };
        table[idx].second = (VcdiffInst){ 1, 1u, 0 };
        idx++;
    }
    initialized = true;
    return table;
}

typedef struct {
    uint64_t nearSlots[4];
    uint64_t sameSlots[3 * 256];
    size_t nextSlot;
} VcdiffAddrCache;

static void VcdiffCacheReset(VcdiffAddrCache* ac) {
    memset(ac, 0, sizeof(*ac));
}

static void VcdiffCacheUpdate(VcdiffAddrCache* ac, uint64_t addr) {
    ac->nearSlots[ac->nextSlot] = addr;
    ac->nextSlot = (ac->nextSlot + 1u) & 3u;
    ac->sameSlots[(size_t)(addr % (3u * 256u))] = addr;
}

static bool VcdiffDecodeAddr(VcdiffAddrCache* ac, uint64_t here, uint8_t mode, const uint8_t* addrBuf, size_t addrLen,
                             size_t* addrPos, uint64_t* outAddr) {
    uint64_t addr = 0;
    if (mode == 0u) {
        if (!ReadVcdiffVarint(addrBuf, addrLen, addrPos, &addr))
            return false;
    } else if (mode == 1u) {
        uint64_t d = 0;
        if (!ReadVcdiffVarint(addrBuf, addrLen, addrPos, &d) || d > here)
            return false;
        addr = here - d;
    } else if (mode < 6u) {
        uint64_t d = 0;
        if (!ReadVcdiffVarint(addrBuf, addrLen, addrPos, &d))
            return false;
        uint64_t base = ac->nearSlots[mode - 2u];
        if (d > UINT64_MAX - base)
            return false;
        addr = base + d;
    } else if (mode < 9u) {
        if (*addrPos >= addrLen)
            return false;
        uint8_t b = addrBuf[(*addrPos)++];
        addr = ac->sameSlots[(size_t)(mode - 6u) * 256u + (size_t)b];
    } else {
        return false;
    }
    VcdiffCacheUpdate(ac, addr);
    *outAddr = addr;
    return true;
}

static bool ApplyVcdiff(const uint8_t* src, size_t srcLen, const uint8_t* patch, size_t patchLen, size_t maxOutLen,
                        uint8_t** outBuf, size_t* outLen, char* errBuf, size_t errBufSize) {
    if (patchLen < 5u) {
        SetErr(errBuf, errBufSize, "VCDIFF/xdelta3 patch is too small (%zu bytes).", patchLen);
        return false;
    }
    const VcdiffCodeEntry* codeTable = GetDefaultVcdiffTable();
    size_t pos = 4u;
    uint8_t hdrInd = patch[pos++];
    if (hdrInd & 0x01u) {
        SetErr(errBuf, errBufSize,
               "Compressed VCDIFF/xdelta3 patches (secondary compression) are not supported. "
               "Re-encode with `xdelta3 -S none` or apply the patch to a .gba file first.");
        return false;
    }
    if (hdrInd & 0x02u) {
        SetErr(errBuf, errBufSize,
               "VCDIFF/xdelta3 patches with a custom code table are not supported. "
               "Apply the patch to a .gba file first.");
        return false;
    }
    if (hdrInd & 0x04u) {
        uint64_t appLen = 0;
        if (!ReadVcdiffVarint(patch, patchLen, &pos, &appLen) || appLen > (uint64_t)(patchLen - pos)) {
            SetErr(errBuf, errBufSize, "VCDIFF application header is truncated or invalid.");
            return false;
        }
        pos += (size_t)appLen;
    }

    uint8_t* out = NULL;
    size_t outCap = 0;
    size_t outSize = 0;
    size_t winIndex = 0;

    while (pos < patchLen) {
        uint8_t winInd = patch[pos++];
        if (winInd & ~0x07u) {
            free(out);
            SetErr(errBuf, errBufSize, "VCDIFF window %zu has unsupported indicator flags (0x%02X).", winIndex,
                   winInd);
            return false;
        }
        bool hasSource = (winInd & 0x01u) != 0u;
        bool hasTarget = (winInd & 0x02u) != 0u;
        bool hasAdler = (winInd & 0x04u) != 0u;
        if (hasSource && hasTarget) {
            free(out);
            SetErr(errBuf, errBufSize, "VCDIFF window %zu sets both VCD_SOURCE and VCD_TARGET.", winIndex);
            return false;
        }

        uint64_t copySrcLen64 = 0, copySrcPos64 = 0;
        if (hasSource || hasTarget) {
            if (!ReadVcdiffVarint(patch, patchLen, &pos, &copySrcLen64) ||
                !ReadVcdiffVarint(patch, patchLen, &pos, &copySrcPos64)) {
                free(out);
                SetErr(errBuf, errBufSize, "VCDIFF window %zu source range is truncated.", winIndex);
                return false;
            }
            if (hasSource) {
                if (copySrcPos64 > (uint64_t)srcLen || copySrcLen64 > (uint64_t)(srcLen - (size_t)copySrcPos64)) {
                    free(out);
                    SetErr(errBuf, errBufSize,
                           "VCDIFF window %zu references source bytes past end of base ROM (expected >= %llu bytes, "
                           "got %zu).",
                           winIndex, (unsigned long long)(copySrcPos64 + copySrcLen64), srcLen);
                    return false;
                }
            } else {
                if (copySrcPos64 > (uint64_t)outSize || copySrcLen64 > (uint64_t)(outSize - (size_t)copySrcPos64)) {
                    free(out);
                    SetErr(errBuf, errBufSize, "VCDIFF window %zu references target bytes not yet decoded.", winIndex);
                    return false;
                }
            }
        }

        uint64_t deltaLen64 = 0;
        if (!ReadVcdiffVarint(patch, patchLen, &pos, &deltaLen64) || deltaLen64 > (uint64_t)(patchLen - pos)) {
            free(out);
            SetErr(errBuf, errBufSize, "VCDIFF window %zu delta payload is truncated.", winIndex);
            return false;
        }
        size_t deltaEnd = pos + (size_t)deltaLen64;

        uint64_t tgtLen64 = 0;
        if (!ReadVcdiffVarint(patch, deltaEnd, &pos, &tgtLen64)) {
            free(out);
            SetErr(errBuf, errBufSize, "VCDIFF window %zu target length is truncated.", winIndex);
            return false;
        }
        if (tgtLen64 > (uint64_t)(maxOutLen - outSize)) {
            free(out);
            SetErr(errBuf, errBufSize, "VCDIFF patched ROM exceeds maximum supported size %zu.", maxOutLen);
            return false;
        }
        if (pos >= deltaEnd) {
            free(out);
            SetErr(errBuf, errBufSize, "VCDIFF window %zu delta indicator is missing.", winIndex);
            return false;
        }
        uint8_t deltaInd = patch[pos++];
        if (deltaInd != 0u) {
            free(out);
            SetErr(errBuf, errBufSize,
                   "Compressed VCDIFF/xdelta3 window %zu (delta_ind=0x%02X) is not supported. "
                   "Re-encode with `xdelta3 -S none` or apply the patch to a .gba file first.",
                   winIndex, deltaInd);
            return false;
        }

        uint64_t addLen64 = 0, instLen64 = 0, addrLen64 = 0;
        if (!ReadVcdiffVarint(patch, deltaEnd, &pos, &addLen64) ||
            !ReadVcdiffVarint(patch, deltaEnd, &pos, &instLen64) ||
            !ReadVcdiffVarint(patch, deltaEnd, &pos, &addrLen64)) {
            free(out);
            SetErr(errBuf, errBufSize, "VCDIFF window %zu section lengths are truncated.", winIndex);
            return false;
        }
        uint32_t expectedAdler = 0;
        if (hasAdler) {
            if (deltaEnd - pos < 4u) {
                free(out);
                SetErr(errBuf, errBufSize, "VCDIFF window %zu Adler-32 checksum is truncated.", winIndex);
                return false;
            }
            expectedAdler = ReadBE32(patch + pos);
            pos += 4u;
        }
        if (addLen64 > (uint64_t)(deltaEnd - pos)) {
            free(out);
            SetErr(errBuf, errBufSize, "VCDIFF window %zu ADD/RUN section is truncated.", winIndex);
            return false;
        }
        const uint8_t* addBuf = patch + pos;
        size_t addLen = (size_t)addLen64;
        pos += addLen;

        if (instLen64 > (uint64_t)(deltaEnd - pos)) {
            free(out);
            SetErr(errBuf, errBufSize, "VCDIFF window %zu instruction section is truncated.", winIndex);
            return false;
        }
        const uint8_t* instBuf = patch + pos;
        size_t instLen = (size_t)instLen64;
        pos += instLen;

        if (addrLen64 > (uint64_t)(deltaEnd - pos) || pos + (size_t)addrLen64 != deltaEnd) {
            free(out);
            SetErr(errBuf, errBufSize, "VCDIFF window %zu address section length mismatch.", winIndex);
            return false;
        }
        const uint8_t* addrBuf = patch + pos;
        size_t addrLen = (size_t)addrLen64;
        pos = deltaEnd;

        size_t winBase = outSize;
        size_t winTgtLen = (size_t)tgtLen64;
        if (!EnsureOutCapacity(&out, &outCap, &outSize, winBase + winTgtLen, maxOutLen, errBuf, errBufSize)) {
            free(out);
            return false;
        }

        size_t copySrcLen = (size_t)copySrcLen64;
        size_t copySrcPos = (size_t)copySrcPos64;
        size_t addPos = 0, instPos = 0, addrPos = 0, outPos = 0;
        VcdiffAddrCache cache;
        VcdiffCacheReset(&cache);

        while (instPos < instLen) {
            uint8_t op = instBuf[instPos++];
            const VcdiffInst ops[2] = { codeTable[op].first, codeTable[op].second };
            for (int k = 0; k < 2; ++k) {
                uint8_t type = ops[k].type;
                if (type == 0u)
                    continue;
                uint64_t sz64 = ops[k].size;
                if (sz64 == 0u) {
                    if (!ReadVcdiffVarint(instBuf, instLen, &instPos, &sz64)) {
                        free(out);
                        SetErr(errBuf, errBufSize, "VCDIFF window %zu instruction size is truncated.", winIndex);
                        return false;
                    }
                }
                if (sz64 > (uint64_t)(winTgtLen - outPos)) {
                    free(out);
                    SetErr(errBuf, errBufSize, "VCDIFF window %zu writes past window end.", winIndex);
                    return false;
                }
                size_t sz = (size_t)sz64;
                if (type == 1u) {
                    /* ADD */
                    if (sz > addLen - addPos) {
                        free(out);
                        SetErr(errBuf, errBufSize, "VCDIFF window %zu ADD overruns data section.", winIndex);
                        return false;
                    }
                    memcpy(out + winBase + outPos, addBuf + addPos, sz);
                    addPos += sz;
                    outPos += sz;
                } else if (type == 2u) {
                    /* RUN */
                    if (addPos >= addLen) {
                        free(out);
                        SetErr(errBuf, errBufSize, "VCDIFF window %zu RUN overruns data section.", winIndex);
                        return false;
                    }
                    uint8_t b = addBuf[addPos++];
                    memset(out + winBase + outPos, b, sz);
                    outPos += sz;
                } else {
                    /* COPY */
                    uint64_t here = (uint64_t)copySrcLen + (uint64_t)outPos;
                    uint64_t addr = 0;
                    if (!VcdiffDecodeAddr(&cache, here, ops[k].mode, addrBuf, addrLen, &addrPos, &addr)) {
                        free(out);
                        SetErr(errBuf, errBufSize, "VCDIFF window %zu COPY address is invalid.", winIndex);
                        return false;
                    }
                    if (addr < (uint64_t)copySrcLen) {
                        size_t a = (size_t)addr;
                        if (hasSource) {
                            if (sz > copySrcLen - a) {
                                free(out);
                                SetErr(errBuf, errBufSize, "VCDIFF window %zu COPY overruns source segment.", winIndex);
                                return false;
                            }
                            memcpy(out + winBase + outPos, src + copySrcPos + a, sz);
                            outPos += sz;
                        } else if (hasTarget) {
                            if (sz > (winBase + outPos) - (copySrcPos + a)) {
                                free(out);
                                SetErr(errBuf, errBufSize, "VCDIFF window %zu COPY overruns target segment.", winIndex);
                                return false;
                            }
                            for (size_t c = 0; c < sz; ++c) {
                                out[winBase + outPos++] = out[copySrcPos + a + c];
                            }
                        } else {
                            free(out);
                            SetErr(errBuf, errBufSize, "VCDIFF window %zu COPY references missing source segment.",
                                   winIndex);
                            return false;
                        }
                    } else {
                        uint64_t tOff64 = addr - (uint64_t)copySrcLen;
                        if (tOff64 >= (uint64_t)outPos) {
                            free(out);
                            SetErr(errBuf, errBufSize, "VCDIFF window %zu self-COPY reads past decoded target.",
                                   winIndex);
                            return false;
                        }
                        size_t tOff = (size_t)tOff64;
                        for (size_t c = 0; c < sz; ++c) {
                            out[winBase + outPos++] = out[winBase + tOff + c];
                        }
                    }
                }
            }
        }

        if (outPos != winTgtLen) {
            free(out);
            SetErr(errBuf, errBufSize, "VCDIFF window %zu decoded %zu bytes (expected %zu).", winIndex, outPos,
                   winTgtLen);
            return false;
        }
        if (hasAdler) {
            uint32_t actualAdler = CalcAdler32(out + winBase, winTgtLen);
            if (actualAdler != expectedAdler) {
                free(out);
                SetErr(errBuf, errBufSize, "VCDIFF Adler-32 mismatch — patch does not match this base ROM.");
                return false;
            }
        }
        winIndex++;
    }

    if (!out) {
        out = (uint8_t*)malloc(1u);
        if (!out) {
            SetErr(errBuf, errBufSize, "Out of memory allocating empty VCDIFF output.");
            return false;
        }
    }
    *outBuf = out;
    *outLen = outSize;
    return true;
}

static size_t CountArmCodeChanges(const uint8_t* src, size_t srcLen, const uint8_t* dst, size_t dstLen) {
    size_t limit = srcLen < dstLen ? srcLen : dstLen;
    if (limit > ARM_CODE_REGION_END)
        limit = ARM_CODE_REGION_END;
    if (limit <= ARM_CODE_REGION_START)
        return 0;
    size_t changed = 0;
    for (size_t i = ARM_CODE_REGION_START; i < limit; ++i) {
        if (src[i] != dst[i])
            changed++;
    }
    return changed;
}

bool Port_RomPatch_Apply(const uint8_t* src, size_t srcLen, const uint8_t* patch, size_t patchLen, size_t maxOutLen,
                         uint8_t** outBuf, size_t* outLen, size_t* outArmCodeChangedBytes, char* errBuf,
                         size_t errBufSize) {
    if (outBuf)
        *outBuf = NULL;
    if (outLen)
        *outLen = 0;
    if (outArmCodeChangedBytes)
        *outArmCodeChangedBytes = 0;
    if (!src || !patch || !outBuf || !outLen) {
        SetErr(errBuf, errBufSize, "Invalid arguments to ROM patcher.");
        return false;
    }

    PortRomPatchFormat fmt = Port_RomPatch_DetectFormat(patch, patchLen);
    bool ok = false;
    switch (fmt) {
        case PORT_ROM_PATCH_IPS:
            ok = ApplyIpsCommon(src, srcLen, patch, patchLen, maxOutLen, false, outBuf, outLen, errBuf, errBufSize);
            break;
        case PORT_ROM_PATCH_IPS32:
            ok = ApplyIpsCommon(src, srcLen, patch, patchLen, maxOutLen, true, outBuf, outLen, errBuf, errBufSize);
            break;
        case PORT_ROM_PATCH_BPS:
            ok = ApplyBps(src, srcLen, patch, patchLen, maxOutLen, outBuf, outLen, errBuf, errBufSize);
            break;
        case PORT_ROM_PATCH_UPS:
            ok = ApplyUps(src, srcLen, patch, patchLen, maxOutLen, outBuf, outLen, errBuf, errBufSize);
            break;
        case PORT_ROM_PATCH_VCDIFF:
            ok = ApplyVcdiff(src, srcLen, patch, patchLen, maxOutLen, outBuf, outLen, errBuf, errBufSize);
            break;
        case PORT_ROM_PATCH_UNKNOWN:
        default:
            SetErr(errBuf, errBufSize,
                   "Unsupported patch format (supported: IPS, IPS32, BPS, UPS, uncompressed VCDIFF/xdelta3).");
            return false;
    }

    if (ok && outArmCodeChangedBytes) {
        *outArmCodeChangedBytes = CountArmCodeChanges(src, srcLen, *outBuf, *outLen);
    }
    return ok;
}
