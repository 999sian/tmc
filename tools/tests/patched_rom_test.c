#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#include "port_rom_picker.h"

/* Stubs for SDL dialog/fs calls unused during buffer validation. */
const char* Port_MacBundle_DataDir(void) { return NULL; }
int Port_RomZip_IsZip(const void* data, size_t len) { (void)data; (void)len; return 0; }
void* Port_RomZip_ExtractGba(const void* data, size_t len, size_t maxBytes, size_t* outLen) {
    (void)data; (void)len; (void)maxBytes; (void)outLen; return NULL;
}

static void write_le32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static void fill_header(uint8_t* rom, const char gameCode[4], uint32_t transOff, uint32_t transPtr,
                        uint32_t fontOff, uint32_t fontPtr) {
    static const uint8_t kLogo[16] = {
        0x24, 0xFF, 0xAE, 0x51, 0x69, 0x9A, 0xA2, 0x21,
        0x3D, 0x84, 0x82, 0x0A, 0x84, 0xE4, 0x09, 0xAD,
    };
    memcpy(rom + 0x04, kLogo, sizeof(kLogo));
    memcpy(rom + 0xAC, gameCode, 4);
    rom[0xB0] = '0';
    rom[0xB1] = '1';
    rom[0xB2] = 0x96;
    uint8_t sum = 0;
    for (size_t i = 0xA0; i <= 0xBC; ++i)
        sum = (uint8_t)(sum + rom[i]);
    rom[0xBD] = (uint8_t)(-(int)(sum + 0x19));
    write_le32(rom + transOff, transPtr);
    write_le32(rom + fontOff, fontPtr);
}

int main(void) {
    /* 16 MiB patched USA ROM */
    uint8_t* rom16 = (uint8_t*)calloc(1, 0x01000000u);
    assert(rom16 != NULL);
    fill_header(rom16, "BZME", 0x109214u + 4u, 0x08E00000u, 0x109248u, 0x08E01000u);
    const char* r = Port_RomPicker_ValidateRomBuffer(rom16, 0x01000000u);
    assert(r != NULL && strcmp(r, "USA (Patched)") == 0);
    assert(!Port_RomPicker_IsKnownRetailSha1(rom16, 0x01000000u));

    /* Stale 0xBD header complement checksum warns instead of rejecting older hacks */
    rom16[0xBD] ^= 0xFF;
    r = Port_RomPicker_ValidateRomBuffer(rom16, 0x01000000u);
    assert(r != NULL && strcmp(r, "USA (Patched)") == 0);
    rom16[0xBD] ^= 0xFF;

    /* Bad game code */
    rom16[0xAF] = 'X';
    assert(Port_RomPicker_ValidateRomBuffer(rom16, 0x01000000u) == NULL);
    fill_header(rom16, "BZME", 0x109214u + 4u, 0x08E00000u, 0x109248u, 0x08E01000u);

    /* Out-of-bounds translation pointer */
    write_le32(rom16 + 0x109214u + 4u, 0x09100000u);
    assert(Port_RomPicker_ValidateRomBuffer(rom16, 0x01000000u) == NULL);

    /* Too small */
    assert(Port_RomPicker_ValidateRomBuffer(rom16, 0x00800000u) == NULL);
    free(rom16);

    /* 32 MiB expanded patched USA ROM with 0x09xxxxxx relocated text/font pointers */
    uint8_t* rom32 = (uint8_t*)calloc(1, 0x02000000u);
    assert(rom32 != NULL);
    fill_header(rom32, "BZME", 0x109214u + 4u, 0x09100000u, 0x109248u, 0x09200000u);
    r = Port_RomPicker_ValidateRomBuffer(rom32, 0x02000000u);
    assert(r != NULL && strcmp(r, "USA (Patched)") == 0);
    assert(!Port_RomPicker_IsKnownRetailSha1(rom32, 0x02000000u));

    /* Oversized (>32 MiB) rejected */
    assert(Port_RomPicker_ValidateRomBuffer(rom32, 0x02000004u) == NULL);
    free(rom32);

    printf("patched_rom_test: PASS\n");
    return 0;
}
