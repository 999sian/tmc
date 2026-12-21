/* Standalone regression tests for port/port_rom_patch.c.
 * Build & run:
 *   cc -I port -O2 -Wall -Wextra -fsanitize=address,undefined \
 *      port/port_rom_patch.c port/port_rom_patch_test.c -o /tmp/rom_patch_test && /tmp/rom_patch_test
 */
#include "port_rom_patch.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t test_crc32(const uint8_t* data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int k = 0; k < 8; ++k) {
            crc = (crc & 1u) ? (0xEDB88320u ^ (crc >> 1)) : (crc >> 1);
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

static uint32_t test_adler32(const uint8_t* data, size_t len) {
    uint32_t a = 1u, b = 0u;
    for (size_t i = 0; i < len; ++i) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

static void push_u8(uint8_t** buf, size_t* len, size_t* cap, uint8_t v) {
    if (*len == *cap) {
        *cap = *cap ? *cap * 2u : 64u;
        *buf = (uint8_t*)realloc(*buf, *cap);
        assert(*buf);
    }
    (*buf)[(*len)++] = v;
}

static void push_bytes(uint8_t** buf, size_t* len, size_t* cap, const void* data, size_t n) {
    const uint8_t* p = (const uint8_t*)data;
    for (size_t i = 0; i < n; ++i)
        push_u8(buf, len, cap, p[i]);
}

static void push_le32(uint8_t** buf, size_t* len, size_t* cap, uint32_t v) {
    push_u8(buf, len, cap, (uint8_t)(v & 0xFFu));
    push_u8(buf, len, cap, (uint8_t)((v >> 8) & 0xFFu));
    push_u8(buf, len, cap, (uint8_t)((v >> 16) & 0xFFu));
    push_u8(buf, len, cap, (uint8_t)((v >> 24) & 0xFFu));
}

static void push_be32(uint8_t** buf, size_t* len, size_t* cap, uint32_t v) {
    push_u8(buf, len, cap, (uint8_t)((v >> 24) & 0xFFu));
    push_u8(buf, len, cap, (uint8_t)((v >> 16) & 0xFFu));
    push_u8(buf, len, cap, (uint8_t)((v >> 8) & 0xFFu));
    push_u8(buf, len, cap, (uint8_t)(v & 0xFFu));
}

static void push_bps_varint(uint8_t** buf, size_t* len, size_t* cap, uint64_t data) {
    for (;;) {
        uint8_t x = (uint8_t)(data & 0x7Fu);
        data >>= 7;
        if (data == 0) {
            push_u8(buf, len, cap, (uint8_t)(0x80u | x));
            break;
        }
        push_u8(buf, len, cap, x);
        data--;
    }
}

static void push_vcd_varint(uint8_t** buf, size_t* len, size_t* cap, uint64_t v) {
    uint8_t tmp[10];
    int n = 0;
    tmp[n++] = (uint8_t)(v & 0x7Fu);
    v >>= 7;
    while (v > 0) {
        tmp[n++] = (uint8_t)(0x80u | (v & 0x7Fu));
        v >>= 7;
    }
    while (n-- > 0)
        push_u8(buf, len, cap, tmp[n]);
}

static void test_extensions_and_detect(void) {
    assert(Port_RomPatch_HasPatchExtension("foo.ips"));
    assert(Port_RomPatch_HasPatchExtension("foo.BPS"));
    assert(Port_RomPatch_HasPatchExtension("foo.ups"));
    assert(Port_RomPatch_HasPatchExtension("foo.xdelta"));
    assert(Port_RomPatch_HasPatchExtension("foo.xdelta3"));
    assert(Port_RomPatch_HasPatchExtension("Patch.delta"));
    assert(Port_RomPatch_HasPatchExtension("rus.vcdiff"));
    assert(!Port_RomPatch_HasPatchExtension("baserom.gba"));
    assert(!Port_RomPatch_HasPatchExtension("archive.zip"));

    assert(Port_RomPatch_DetectFormat((const uint8_t*)"PATCH", 5) == PORT_ROM_PATCH_IPS);
    assert(Port_RomPatch_DetectFormat((const uint8_t*)"IPS32", 5) == PORT_ROM_PATCH_IPS32);
    assert(Port_RomPatch_DetectFormat((const uint8_t*)"BPS1", 4) == PORT_ROM_PATCH_BPS);
    assert(Port_RomPatch_DetectFormat((const uint8_t*)"UPS1", 4) == PORT_ROM_PATCH_UPS);
    const uint8_t vcd[4] = { 0xD6, 0xC3, 0xC4, 0x00 };
    assert(Port_RomPatch_DetectFormat(vcd, 4) == PORT_ROM_PATCH_VCDIFF);
    assert(Port_RomPatch_DetectFormat((const uint8_t*)"NOPE", 4) == PORT_ROM_PATCH_UNKNOWN);
}

static void test_ips(void) {
    uint8_t src[16] = "0123456789ABCDEF";
    const uint8_t patch[] = {
        'P', 'A', 'T', 'C', 'H',
        0x00, 0x00, 0x04, 0x00, 0x03, 'X', 'Y', 'Z',       /* normal hunk at 4 */
        0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x04, 0xAA,    /* RLE hunk expanding to 20 bytes */
        'E', 'O', 'F',
    };
    uint8_t* out = NULL;
    size_t outLen = 0, armChanged = 99;
    char err[256] = { 0 };
    assert(Port_RomPatch_Apply(src, sizeof(src), patch, sizeof(patch), 64, &out, &outLen, &armChanged, err,
                               sizeof(err)));
    assert(outLen == 20);
    assert(memcmp(out, "0123XYZ789ABCDEF\xAA\xAA\xAA\xAA", 20) == 0);
    assert(armChanged == 0);
    free(out);

    /* IPS truncation extension */
    const uint8_t truncPatch[] = { 'P', 'A', 'T', 'C', 'H', 'E', 'O', 'F', 0x00, 0x00, 0x08 };
    assert(Port_RomPatch_Apply(src, sizeof(src), truncPatch, sizeof(truncPatch), 64, &out, &outLen, NULL, err,
                               sizeof(err)));
    assert(outLen == 8 && memcmp(out, "01234567", 8) == 0);
    free(out);

    /* Size cap rejection */
    assert(!Port_RomPatch_Apply(src, sizeof(src), patch, sizeof(patch), 18, &out, &outLen, NULL, err, sizeof(err)));
    assert(err[0] != '\0');
}

static void test_ips32(void) {
    uint8_t src[8] = "ABCDEFGH";
    const uint8_t patch[] = {
        'I', 'P', 'S', '3', '2',
        0x00, 0x00, 0x00, 0x08, 0x00, 0x02, '!', '?',
        'E', 'E', 'O', 'F',
    };
    uint8_t* out = NULL;
    size_t outLen = 0;
    char err[256] = { 0 };
    assert(Port_RomPatch_Apply(src, sizeof(src), patch, sizeof(patch), 64, &out, &outLen, NULL, err, sizeof(err)));
    assert(outLen == 10 && memcmp(out, "ABCDEFGH!?", 10) == 0);
    free(out);
}

static void test_bps(void) {
    const uint8_t src[8] = "ABCDEFGH";
    const uint8_t tgt[12] = "ABZZEFGHAAAA";

    uint8_t* patch = NULL;
    size_t plen = 0, pcap = 0;
    push_bytes(&patch, &plen, &pcap, "BPS1", 4);
    push_bps_varint(&patch, &plen, &pcap, sizeof(src));
    push_bps_varint(&patch, &plen, &pcap, sizeof(tgt));
    push_bps_varint(&patch, &plen, &pcap, 0); /* metadata len */
    /* SourceRead 2 -> "AB" */
    push_bps_varint(&patch, &plen, &pcap, ((2u - 1u) << 2) | 0u);
    /* TargetRead 2 -> "ZZ" */
    push_bps_varint(&patch, &plen, &pcap, ((2u - 1u) << 2) | 1u);
    push_bytes(&patch, &plen, &pcap, "ZZ", 2);
    /* SourceCopy 4 from offset 4 -> "EFGH" */
    push_bps_varint(&patch, &plen, &pcap, ((4u - 1u) << 2) | 2u);
    push_bps_varint(&patch, &plen, &pcap, (4u << 1) | 0u);
    /* TargetCopy 4 from offset 0 -> wait: test overlapping RLE from offset 0 ("A" at index 0 -> not contiguous, so
     * use TargetRead "A" then TargetCopy 3 overlapping at offset 8). */
    push_bps_varint(&patch, &plen, &pcap, ((1u - 1u) << 2) | 1u);
    push_u8(&patch, &plen, &pcap, 'A');
    push_bps_varint(&patch, &plen, &pcap, ((3u - 1u) << 2) | 3u);
    push_bps_varint(&patch, &plen, &pcap, (8u << 1) | 0u);

    push_le32(&patch, &plen, &pcap, test_crc32(src, sizeof(src)));
    push_le32(&patch, &plen, &pcap, test_crc32(tgt, sizeof(tgt)));
    push_le32(&patch, &plen, &pcap, test_crc32(patch, plen));

    uint8_t* out = NULL;
    size_t outLen = 0;
    char err[256] = { 0 };
    assert(Port_RomPatch_Apply(src, sizeof(src), patch, plen, 64, &out, &outLen, NULL, err, sizeof(err)));
    assert(outLen == sizeof(tgt) && memcmp(out, tgt, sizeof(tgt)) == 0);
    free(out);

    /* Corrupt source byte rejected by CRC32 */
    uint8_t badSrc[8] = "XBCDEFGH";
    assert(!Port_RomPatch_Apply(badSrc, sizeof(badSrc), patch, plen, 64, &out, &outLen, NULL, err, sizeof(err)));
    free(patch);
}

static void test_ups(void) {
    const uint8_t src[8] = "ABCDEFGH";
    const uint8_t tgt[10] = "ABXYEFGH!#";

    uint8_t* patch = NULL;
    size_t plen = 0, pcap = 0;
    push_bytes(&patch, &plen, &pcap, "UPS1", 4);
    push_bps_varint(&patch, &plen, &pcap, sizeof(src));
    push_bps_varint(&patch, &plen, &pcap, sizeof(tgt));
    /* Hunk 1: skip 2, xor 'C'^'X', 'D'^'Y', 0x00 */
    push_bps_varint(&patch, &plen, &pcap, 2);
    push_u8(&patch, &plen, &pcap, (uint8_t)('C' ^ 'X'));
    push_u8(&patch, &plen, &pcap, (uint8_t)('D' ^ 'Y'));
    push_u8(&patch, &plen, &pcap, 0);
    /* Cursor now at 5; skip 3 to reach 8, xor '!', '#', 0x00 */
    push_bps_varint(&patch, &plen, &pcap, 3);
    push_u8(&patch, &plen, &pcap, '!');
    push_u8(&patch, &plen, &pcap, '#');
    push_u8(&patch, &plen, &pcap, 0);

    push_le32(&patch, &plen, &pcap, test_crc32(src, sizeof(src)));
    push_le32(&patch, &plen, &pcap, test_crc32(tgt, sizeof(tgt)));
    push_le32(&patch, &plen, &pcap, test_crc32(patch, plen));

    uint8_t* out = NULL;
    size_t outLen = 0;
    char err[256] = { 0 };
    assert(Port_RomPatch_Apply(src, sizeof(src), patch, plen, 64, &out, &outLen, NULL, err, sizeof(err)));
    assert(outLen == sizeof(tgt) && memcmp(out, tgt, sizeof(tgt)) == 0);
    free(out);
    free(patch);
}

static void test_vcdiff(void) {
    const uint8_t src[16] = "0123456789ABCDEF";
    /* Target = "01234567" (COPY 8 from src@0) + "ZZZZ" (RUN 4 'Z') + "hi" (ADD 2 "hi") + "hihi" (self COPY 4 from tgt@12) */
    const uint8_t tgt[18] = "01234567ZZZZhihihi";

    uint8_t* addBuf = NULL;
    size_t addLen = 0, addCap = 0;
    uint8_t* instBuf = NULL;
    size_t instLen = 0, instCap = 0;
    uint8_t* addrBuf = NULL;
    size_t addrLen = 0, addrCap = 0;

    /* COPY size=8 mode=0 (entry 19 + (8-3) = 24) from addr 0 */
    push_u8(&instBuf, &instLen, &instCap, 24);
    push_vcd_varint(&addrBuf, &addrLen, &addrCap, 0);
    /* RUN size=4 (entry 0, varint 4), byte 'Z' */
    push_u8(&instBuf, &instLen, &instCap, 0);
    push_vcd_varint(&instBuf, &instLen, &instCap, 4);
    push_u8(&addBuf, &addLen, &addCap, 'Z');
    /* ADD size=2 (entry 1 + 2 = 3), bytes "hi" */
    push_u8(&instBuf, &instLen, &instCap, 3);
    push_bytes(&addBuf, &addLen, &addCap, "hi", 2);
    /* Self COPY size=4 mode=0 (entry 19 + 1 = 20) from addr = srcLen(16) + 12 = 28 */
    push_u8(&instBuf, &instLen, &instCap, 20);
    push_vcd_varint(&addrBuf, &addrLen, &addrCap, 28);

    uint8_t* delta = NULL;
    size_t deltaLen = 0, deltaCap = 0;
    push_vcd_varint(&delta, &deltaLen, &deltaCap, sizeof(tgt));
    push_u8(&delta, &deltaLen, &deltaCap, 0); /* delta_ind = uncompressed */
    push_vcd_varint(&delta, &deltaLen, &deltaCap, addLen);
    push_vcd_varint(&delta, &deltaLen, &deltaCap, instLen);
    push_vcd_varint(&delta, &deltaLen, &deltaCap, addrLen);
    push_be32(&delta, &deltaLen, &deltaCap, test_adler32(tgt, sizeof(tgt)));
    push_bytes(&delta, &deltaLen, &deltaCap, addBuf, addLen);
    push_bytes(&delta, &deltaLen, &deltaCap, instBuf, instLen);
    push_bytes(&delta, &deltaLen, &deltaCap, addrBuf, addrLen);

    uint8_t* patch = NULL;
    size_t plen = 0, pcap = 0;
    const uint8_t hdr[5] = { 0xD6, 0xC3, 0xC4, 0x00, 0x04 }; /* VCD_APPHEADER */
    push_bytes(&patch, &plen, &pcap, hdr, sizeof(hdr));
    push_vcd_varint(&patch, &plen, &pcap, 4);
    push_bytes(&patch, &plen, &pcap, "test", 4);
    push_u8(&patch, &plen, &pcap, 0x05); /* VCD_SOURCE | VCD_ADLER32 */
    push_vcd_varint(&patch, &plen, &pcap, sizeof(src));
    push_vcd_varint(&patch, &plen, &pcap, 0);
    push_vcd_varint(&patch, &plen, &pcap, deltaLen);
    push_bytes(&patch, &plen, &pcap, delta, deltaLen);

    uint8_t* out = NULL;
    size_t outLen = 0;
    char err[256] = { 0 };
    assert(Port_RomPatch_Apply(src, sizeof(src), patch, plen, 64, &out, &outLen, NULL, err, sizeof(err)));
    assert(outLen == sizeof(tgt) && memcmp(out, tgt, sizeof(tgt)) == 0);
    free(out);

    /* Wrong base ROM triggers Adler-32 mismatch */
    uint8_t badSrc[16] = "X123456789ABCDEF";
    err[0] = '\0';
    assert(!Port_RomPatch_Apply(badSrc, sizeof(badSrc), patch, plen, 64, &out, &outLen, NULL, err, sizeof(err)));
    assert(strstr(err, "Adler-32") != NULL);

    /* Compressed VCD_DECOMPRESS header cleanly rejected */
    const uint8_t compHdr[5] = { 0xD6, 0xC3, 0xC4, 0x00, 0x01 };
    err[0] = '\0';
    assert(!Port_RomPatch_Apply(src, sizeof(src), compHdr, sizeof(compHdr), 64, &out, &outLen, NULL, err, sizeof(err)));
    assert(strstr(err, "Compressed") != NULL);

    /* Cap rejection */
    assert(!Port_RomPatch_Apply(src, sizeof(src), patch, plen, 10, &out, &outLen, NULL, err, sizeof(err)));

    free(addBuf);
    free(instBuf);
    free(addrBuf);
    free(delta);
    free(patch);
}

static void test_arm_change_counter(void) {
    size_t sz = 0x0C0000u;
    uint8_t* src = (uint8_t*)calloc(1, sz);
    assert(src);
    /* Modify 3 bytes inside [0x000200, 0x0B0000) and 2 bytes outside at 0x0B5000 */
    const uint8_t patch[] = {
        'P', 'A', 'T', 'C', 'H',
        0x00, 0x03, 0x00, 0x00, 0x03, 0x11, 0x22, 0x33,
        0x0B, 0x50, 0x00, 0x00, 0x02, 0x44, 0x55,
        'E', 'O', 'F',
    };
    uint8_t* out = NULL;
    size_t outLen = 0, armChanged = 0;
    char err[256] = { 0 };
    assert(Port_RomPatch_Apply(src, sz, patch, sizeof(patch), sz, &out, &outLen, &armChanged, err, sizeof(err)));
    assert(armChanged == 3);
    free(out);
    free(src);
}

int main(void) {
    test_extensions_and_detect();
    test_ips();
    test_ips32();
    test_bps();
    test_ups();
    test_vcdiff();
    test_arm_change_counter();
    printf("port_rom_patch_test: ALL PASS\n");
    return 0;
}
