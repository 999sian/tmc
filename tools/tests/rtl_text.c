/* Runs src/text.c and port/port_rtl_text.c on a made-up font and string table.
 * No ROM and no real glyphs: glyph n is a bar of colour n % 13 + 1 on row 12. */
#include "global.h"
#include "main.h"
#include "message.h"
#include "port_gba_mem.h"
#include "port_rom.h"
#include "port_rtl_text.h"
#include "save.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

enum { ROM_SIZE = 0x20000, TABLE = 0x1000, OTHER_TABLE = 0x3000, FONT = 0x8000, RETAIL = 0x10000, STRING = 0x40 };
/* The made-up script: a letter that joins on both sides, one that joins to the
 * previous letter only, one that never joins, a symbol, a stroke and a mark. */
enum { DUAL = 0xa0, RIGHT, ALONE, SYMBOL, STROKE, MARK, LINE = 0x80 };
enum { G_DUAL = 0, G_RIGHT = 4, G_ALONE = 6, G_SYMBOL, G_LIGATURE, G_STROKE = 10, G_MARK, GLYPHS };
#define SHAPED(glyph) (9 << 8 | (glyph))

u32 GetCharacter(Token*);
u32 ShowTextBox(uintptr_t, const Font*);

u8 gEwram[0x40000], gVram[0x18000], gIwram[0x8000], gIoMem[0x400];
u16 gBgPltt[256], gObjPltt[256], gOamMem[0x200];
u8* gRomData;
u32 gRomSize = ROM_SIZE;
int gActiveRegion = TMC_REGION_USA;
SaveFile gSave;
u32* gTranslations[16];
void *gTextVariableSources[5], *gUnk_08109248[9], *gUnk_081092AC[10];
u8 gUnk_08109244[4], gUnk_0810926C[64], gUnk_081092D4[346], gUnk_0810942E[160], gUnk_081094CE[1378];
static struct {
    u8 text[0xd00];
    u8 guard[0x400];
} sCanvas;

void Port_LogRomAccess(u32 address, const char* caller) {
    (void)address, (void)caller;
}
void Port_LogTextLookup(u32 language, u32 index) {
    (void)language, (void)index;
}
void Port_DecodeFontGBA(const void* data, Font* font) {
    (void)data, (void)font;
}
void* port_resolve_addr(uintptr_t address) {
    return address < 0x10000000u ? gba_TryMemPtr((u32)address) : (void*)address;
}
void LoadResourceAsync(const void* src, void* dest, u32 size) {
    memcpy(dest, src, size);
}
void MemFill32(u32 value, void* dest, u32 size) {
    for (u32* p = dest; size >= 4; size -= 4)
        *p++ = value;
}
void MemClear(void* dest, u32 size) {
    memset(dest, 0, size);
}
void MemCopy(const void* src, void* dest, u32 size) {
    memcpy(dest, src, size);
}
u32 WriteBit(void* bits, u32 bit) {
    u32* word = (u32*)bits + bit / 32;
    u32 old = *word & 1u << bit % 32;
    *word |= 1u << bit % 32;
    return old;
}
u32 DecToHex(u32 value) {
    return value;
}

void DispMessageFrame(u16* dest, s32 width, s32 height, u32 tile) {
    (void)dest, (void)width, (void)height, (void)tile;
}

static void Put32(u32 offset, u32 value) {
    memcpy(gRomData + offset, &value, 4);
}

static void BuildTable(u32 offset) {
    Put32(offset, 4);     /* one category */
    Put32(offset + 4, 8); /* two strings */
    Put32(offset + 8, STRING);
    strcpy((char*)gRomData + offset + 4 + STRING, "x");
}

static u32 BuildFont(void) {
    static const u8 letters[] = { G_DUAL, 2, G_RIGHT, 1, G_ALONE, 0 };
    static const u8 ligature[] = { DUAL, RIGHT, G_LIGATURE, 0 };
    static const u8 extras[] = { G_STROKE, 0, 1, 0, G_MARK, 1, 1, 0 };
    u8* p = gRomData + FONT;
    memcpy(p, "RTLFONT\x01", 8);
    p[8] = DUAL, p[9] = 3, p[10] = 1, p[11] = LINE, p[12] = GLYPHS, p[13] = 0, p[14] = 1, p[15] = 2;
    memset(p + 16, 0, 4);
    p += 20;
    memcpy(p, letters, sizeof(letters)), p += sizeof(letters);
    *p++ = G_SYMBOL;
    memcpy(p, ligature, sizeof(ligature)), p += sizeof(ligature);
    memcpy(p, extras, sizeof(extras)), p += sizeof(extras);
    for (int glyph = 0; glyph < GLYPHS; glyph++) /* U+0641 onwards; the ligature has two letters */
        *p++ = 0x41 + glyph, *p++ = 6, *p++ = glyph == G_LIGATURE ? 0x61 : 0, *p++ = glyph == G_LIGATURE ? 6 : 0;
    for (int glyph = 0; glyph < GLYPHS * 2; glyph++)
        *p++ = glyph % GLYPHS == G_MARK ? 2 : 4 + glyph % GLYPHS % 3;
    for (int outlined = 0; outlined < 2; outlined++)
        for (int glyph = 0; glyph < GLYPHS; glyph++, p += 192) {
            const int row = glyph == G_MARK ? outlined : 12;
            memset(p, 0, 192);
            memset(p + row * 12, (glyph % 13 + 1) * 0x11, 2);
        }
    for (int i = 0; i < 2 * (GLYPHS + 2); i++) /* marks: centre 2, row 5 above and 14 below */
        *p++ = 4, *p++ = 5, *p++ = 4, *p++ = 14;
    return p - (gRomData + FONT);
}

static void Install(u32 table, u32 fontSize) {
    memcpy(gRomData + table - 16, "PICORTL\x01", 8);
    Put32(table - 8, 0x08000000 + FONT);
    Put32(table - 4, fontSize);
    Port_RtlText_Reset();
}

static void Setup(void) {
    gRomData = calloc(1, ROM_SIZE);
    for (u32 i = RETAIL; i < ROM_SIZE; i += 0x40) /* 5 pixels wide, colour 14 on row 0 */
        Put32(i, 0xfffeeeee);
    for (int i = 0; i < 9; i++)
        gUnk_08109248[i] = gRomData + RETAIL;
    for (int i = 0; i < 0x20; i++) /* colour n is drawn as n */
        for (int base = 0; base + i < 160; base += 0x20)
            gUnk_0810942E[base + i] = i < 16 ? i : (i - 16) << 4;
    BuildTable(TABLE);
    BuildTable(OTHER_TABLE);
    gTranslations[1] = (u32*)(gRomData + TABLE);
    gTranslations[2] = (u32*)(gRomData + OTHER_TABLE);
    gSaveHeader->language = 1;
}

/* Off: every byte pair and long random strings read exactly like before. */
static void CheckOff(void) {
    assert(!Port_RtlText_IsActive());
    srand(1);
    for (u32 n = 0; n < 0x10000 + 20000; n++) {
        u8 text[64] = { n, n >> 8 };
        Token a, b;
        u32 code, count = 0;
        for (int i = 0; n >= 0x10000 && i < 60; i++)
            text[i] = rand() % 4 ? 0x20 + rand() % 0xe0 : 1 + rand() % 0xff;
        for (int i = 0; i < 64; i++) /* leave out jumps to other strings and inserted values */
            if (text[i] == 6 || text[i] == 7)
                text[i] = 'a';
        InitToken(&a, (uintptr_t)text);
        b = a;
        do {
            code = GetCharacter(&a);
            assert(code == GetCharacterRaw(&b) && !Port_RtlText_IsShaped(code));
            assert(memcmp(&a, &b, sizeof(a)) == 0 && !a.rtl);
        } while (code != 0 && ++count < 80);
    }
}

static void Expect(const char* text, const u16* codes) {
    Token token;
    InitToken(&token, (uintptr_t)text);
    do {
        u32 code = GetCharacter(&token);
        if (code != *codes) {
            fprintf(stderr, "read %x, expected %x\n", code, *codes);
            abort();
        }
    } while (*codes++ != 0);
}
#define EXPECT(text, ...) Expect(text, (const u16[]){ __VA_ARGS__, 0 })

static void CheckShaping(void) {
    EXPECT("\x80\xa0", SHAPED(0));
    EXPECT("\x80\xa0\xa0\xa0", SHAPED(2), SHAPED(3), SHAPED(1));
    EXPECT("\x80\xa1\xa0\xa2\xa1", SHAPED(G_RIGHT), SHAPED(0), SHAPED(G_ALONE), SHAPED(G_RIGHT));
    EXPECT("\x80\xa0\xa1\xa0", SHAPED(G_LIGATURE), SHAPED(0));
    EXPECT("\x80\xa0\xa0\xa1", SHAPED(2), SHAPED(G_LIGATURE + 1));
    /* a colour change does not break a word, a space or a symbol does */
    EXPECT("\x80\xa0\x02\x01\xa0", SHAPED(2), 7, SHAPED(1));
    EXPECT("\x80\xa0 \xa0\xa3\xa0", SHAPED(0), 0x120, SHAPED(0), SHAPED(G_SYMBOL), SHAPED(0));
    /* a stroke joins on both sides whatever follows it */
    EXPECT("\x80\xa0\xa4.", SHAPED(2), SHAPED(G_STROKE), 0x12e);
    EXPECT("\x80\xa4\xa0", SHAPED(G_STROKE), SHAPED(1));
    /* marks come with their letter, and joins and ligatures look through them */
    EXPECT("\x80\xa0\xa5\xa0", SHAPED(2), SHAPED(1));
    EXPECT("\x80\xa0\xa5\xa1\xa5", SHAPED(G_LIGATURE));
    EXPECT("\x80\xa5\xa5\xa2", SHAPED(G_ALONE));
    /* brackets turn round on a right-to-left line only */
    EXPECT("\x80(\xa2)\n(", 0x129, SHAPED(G_ALONE), 0x128, 1, 0x128);
    assert(Port_RtlText_MirrorKeys(DPAD_LEFT | A_BUTTON) == (DPAD_RIGHT | A_BUTTON));
}

static bool IsRtl(const char* text) {
    Token token;
    InitToken(&token, (uintptr_t)text);
    return Port_RtlText_LineIsRtl(&token);
}

/* The first letter of a line decides, not the icons, digits and spaces before it. */
static void CheckDirection(void) {
    assert(IsRtl("\x80\xa0") && IsRtl("\xa0") && IsRtl("\x80 A"));
    assert(IsRtl("\x0f\x1a\x80\xa0\x0f\x1a") && IsRtl("\x0f\x1a \xa0") && IsRtl("12. \xa0"));
    assert(!IsRtl("A \xa0") && !IsRtl("\x0f\x1a" "A\x0f\x1a") && !IsRtl("12") && !IsRtl(""));
    assert(!IsRtl("\x0f\x1a\n\x80\xa0")); /* only this line counts */
}

static u32 Pixel(int x, int y) {
    const u8 pair = sCanvas.text[(x >> 3) * 0x40 + y * 4 + (x & 7) / 2];
    return x & 1 ? pair >> 4 : pair & 0xf;
}

static void Draw(const char* text) {
    static u16 map[0x400];
    static u8 tiles[0x4000];
    Font font = { .dest = map, .gfx_dest = tiles, .buffer_loc = sCanvas.text, .gfx_src = 1, .width = 64 };
    memset(&sCanvas, 0x5a, sizeof(sCanvas));
    ShowTextBox((uintptr_t)text, &font);
    for (u32 i = 0; i < sizeof(sCanvas.guard); i++)
        assert(sCanvas.guard[i] == 0x5a);
}

static void CheckBar(int right, int width, int glyph) {
    for (int x = right - width; x < right; x++)
        assert(Pixel(x, 12) == (u32)(x - (right - width) < 4 ? glyph % 13 + 1 : 0));
}

static void CheckDrawing(void) {
    Draw("\x80\xa1\xa2"); /* the first letter ends at the right edge, the second is left of it */
    CheckBar(64, 5, G_RIGHT);
    CheckBar(59, 4, G_ALONE);
    assert(Pixel(54, 12) == 0);
    Draw("\x80\xa2\xa5\xa2"); /* a mark takes no room */
    CheckBar(64, 4, G_ALONE);
    CheckBar(60, 4, G_ALONE);
    assert(Pixel(61, 5) == G_MARK + 1 && Pixel(62, 5) == G_MARK + 1 && Pixel(60, 5) == 0 && Pixel(63, 5) == 0);
    Draw("\x80\xa2"
         "12"
         "\xa2"); /* a number keeps its own order, between the letters */
    CheckBar(64, 4, G_ALONE);
    assert(Pixel(50, 0) == 14 && Pixel(59, 0) == 14 && Pixel(49, 0) != 14);
    CheckBar(50, 4, G_ALONE);
    Draw("\x0f\x1a\x80\xa1\xa2"); /* an icon before the text comes first: at the right edge */
    CheckBar(59, 5, G_RIGHT);
    CheckBar(54, 4, G_ALONE);
}

static void CheckSpeech(void) {
    Token token;
    char text[64] = "";
    size_t length = 0;
    InitToken(&token, (uintptr_t)"\x80\xa0\xa5\xa1\xa5");
    u32 code = GetCharacter(&token);
    assert(Port_RtlText_AppendUtf8(&token, text, sizeof(text), &length, code));
    assert(strcmp(text, "\xd9\x89\xd9\x8c\xd9\xa1\xd9\x8c") == 0); /* letter, mark, letter, mark */
    length = 0;
    assert(!Port_RtlText_AppendUtf8(&token, text, 8, &length, code) && length == 0);
}

/* A damaged marker or font block turns the feature off or draws rubbish, but never leaves the canvas. */
static void CheckDamage(u32 fontSize) {
    static const char text[] = "\x80\xa0\xa5\xa1 \xa0\xa4\xa3 12 \xa0\xa5\xa5\xa5\xa2\xa1\xa0\xa0\xa0\xa0\xa0\xa0\xa0";
    u8* good = malloc(ROM_SIZE);
    memcpy(good, gRomData, ROM_SIZE);
    for (u32 size = 0; size < fontSize; size += size < 64 ? 1 : 97) {
        Install(TABLE, size);
        assert(!Port_RtlText_IsActive());
    }
    memcpy(gRomData, good, ROM_SIZE);
    Put32(TABLE - 8, 0x08000000 + ROM_SIZE - 8);
    Port_RtlText_Reset();
    assert(!Port_RtlText_IsActive());
    srand(2);
    for (int n = 0; n < 30000; n++) {
        memcpy(gRomData, good, ROM_SIZE);
        for (int i = rand() % 3; i >= 0; i--) {
            const u32 at = rand() % 160;
            gRomData[rand() % 4 ? FONT + at : TABLE - 16 + at % 16] = rand();
        }
        Port_RtlText_Reset();
        Draw(text);
    }
    memcpy(gRomData, good, ROM_SIZE);
    Port_RtlText_Reset();
    free(good);
}

int main(void) {
    u32 fontSize;
    Setup();
    fontSize = BuildFont();
    CheckOff(); /* a font without a marker does nothing */
    Install(TABLE, fontSize);
    assert(Port_RtlText_IsActive());
    CheckShaping();
    CheckDirection();
    CheckDrawing();
    CheckSpeech();
    CheckDamage(fontSize);
    assert(Port_RtlText_IsActive());
    gSaveHeader->language = 2; /* another language of the same ROM */
    CheckOff();
    gSaveHeader->language = 1;
    gRomData[TABLE - 16 + 7] = 2; /* a later version of the format */
    Port_RtlText_Reset();
    CheckOff();
    puts("PASS: right-to-left text");
    return 0;
}
