#include "port_tts_text.h"

/* Western font bank, as decoded by tools/src/tmc_strings/main.cpp. The
 * upper half has game-specific glyphs and holes, so it is not Windows-1252. */
static const uint16_t sWesternGlyphs[128] = {
    /* 80 */ 0,      0,      0x002C, 0,      0x201E, 0x22EF, 0,      0,
    /* 88 */ 0,      0,      0x0160, 0x2039, 0x0152, 0,      0x017D, 0,
    /* 90 */ 0,      0x2018, 0x2019, 0x201C, 0x201D, 0x00B7, 0,      0,
    /* 98 */ 0,      0x2122, 0x0161, 0x203A, 0x0153, 0,      0x017E, 0x0178,
    /* A0 */ 0,      0x00A1, 0,      0x266A, 0,      0,      0,      0,
    /* A8 */ 0,      0,      0x00AA, 0x00AB, 0,      0,      0,      0,
    /* B0 */ 0x00BA, 0,      0,      0,      0x0027, 0,      0,      0x00B4,
    /* B8 */ 0,      0,      0x00BA, 0x00BB, 0,      0,      0,      0x00BF,
    /* C0 */ 0x00C0, 0x00C1, 0x00C2, 0x00C3, 0x00C4, 0x00C5, 0x00C6, 0x00C7,
    /* C8 */ 0x00C8, 0x00C9, 0x00CA, 0x00CB, 0x00CC, 0x00CD, 0x00CE, 0x00CF,
    /* D0 */ 0x0110, 0x00D1, 0x00D2, 0x00D3, 0x00D4, 0x00D5, 0x00D6, 0x00D7,
    /* D8 */ 0x00D8, 0x00D9, 0x00DA, 0x00DB, 0x00DC, 0x00DD, 0x00DE, 0x00DF,
    /* E0 */ 0x00E0, 0x00E1, 0x00E2, 0x00E3, 0x00E4, 0x00E5, 0x00E6, 0x00E7,
    /* E8 */ 0x00E8, 0x00E9, 0x00EA, 0x00EB, 0x00EC, 0x00ED, 0x00EE, 0x00EF,
    /* F0 */ 0x00F0, 0x00F1, 0x00F2, 0x00F3, 0x00F4, 0x00F5, 0x00F6, 0x00F7,
    /* F8 */ 0x00F8, 0x00F9, 0x00FA, 0x00FB, 0x00FC, 0x00FD, 0x00FE, 0x00FF,
};

bool Port_TTS_AppendTextGlyph(char* text, size_t capacity, size_t* length, uint32_t token, bool western) {
    if ((token >> 8) != 1)
        return true;

    uint8_t glyph = (uint8_t)token;
    if (glyph < 0x20 || glyph == 0x7F || (!western && glyph >= 0x80))
        return true;

    uint16_t code = glyph < 0x80 ? glyph : sWesternGlyphs[glyph - 0x80];
    if (western && glyph == 0x5C)
        code = '\'';
    if (code == 0)
        return true;

    size_t width = code < 0x80 ? 1 : (code < 0x800 ? 2 : 3);
    if (*length >= capacity || width >= capacity - *length)
        return false;

    char* out = text + *length;
    if (width == 1) {
        out[0] = (char)code;
    } else if (width == 2) {
        out[0] = (char)(0xC0 | (code >> 6));
        out[1] = (char)(0x80 | (code & 0x3F));
    } else {
        out[0] = (char)(0xE0 | (code >> 12));
        out[1] = (char)(0x80 | ((code >> 6) & 0x3F));
        out[2] = (char)(0x80 | (code & 0x3F));
    }
    *length += width;
    out[width] = '\0';
    return true;
}
