/* Runs src/text.c and port/port_rtl_text.c on a made-up font and string table.
 * No ROM and no real glyphs: glyph n is a bar of colour n % 13 + 1 on row 12. */
#include "global.h"
#include "main.h"
#include "message.h"
#include "port_gba_mem.h"
#include "port_rom.h"
#include "port_rtl_outline.h"
#include "port_rtl_text.h"
#include "port_text_layer.h"
#include "cpu/mode1.h"
#include "virtuappu.h"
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

u8 gEwram[0x40000], gVram[0x18000], gIwram[0x8000], gIoMem[0x400], gTextGfxBuffer[0xd00];
u16 gBgPltt[256], gObjPltt[256], gOamMem[0x200];
u8* gRomData;
u32 gRomSize = ROM_SIZE;
int gActiveRegion = TMC_REGION_USA;
SaveFile gSave;
u32* gTranslations[16];
TextRender gTextRender;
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
    /* Static data of a program that is not position independent has low addresses too. */
    void* memory = address < 0x10000000u ? gba_TryMemPtr((u32)address) : NULL;
    return memory != NULL ? memory : (void*)address;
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
    /* so do marks and ligatures; the second letter is left out when its turn comes */
    EXPECT("\x80\xa0\x02\x01\xa5\xa0", SHAPED(2), 7, SHAPED(1));
    EXPECT("\x80\xa0\x02\x01\xa1\xa0", SHAPED(G_LIGATURE), 7, SHAPED(0));
    EXPECT("\x80\xa0\xa0\xa5\x02\x01\xa5\x02\x02\xa1\xa5\xa1", SHAPED(2), SHAPED(G_LIGATURE + 1), 7, 7, SHAPED(G_RIGHT));
    EXPECT("\x80\xa0\x02\x01\n\xa1", SHAPED(0), 7, 1, SHAPED(G_RIGHT));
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

/* Side by side answers: the line with the arrow decides, not the question. */
static bool ChoiceIsRtl(const char* text) {
    char* string = (char*)gRomData + TABLE + 4 + STRING;
    strcpy(string, text);
    const bool rtl = Port_RtlText_ChoiceIsRtl(1);
    strcpy(string, "x");
    return rtl;
}

static void CheckChoice(void) {
    assert(ChoiceIsRtl("\x80\xa0\n\n\x80\x0f\x01 \xa0  \x0f\x02 \xa1\n\nA"));
    assert(ChoiceIsRtl("A\n\x0f\x01 \xa0  \x0f\x02 \xa1"));
    assert(!ChoiceIsRtl("\x80\xa0\n\n\x0f\x01 A  \x0f\x02 B\n\n\x80\xa0"));
    assert(ChoiceIsRtl("\x80\xa0\nA") && !ChoiceIsRtl("A\nB"));
}

static u32 Pixel(int x, int y) {
    const u8 pair = sCanvas.text[(x >> 3) * 0x40 + y * 4 + (x & 7) / 2];
    return x & 1 ? pair >> 4 : pair & 0xf;
}

static u16 sMap[0x400];
static u8 sTiles[0x4000];

static void Draw(const char* text) {
    Font font = { .dest = sMap, .gfx_dest = sTiles, .buffer_loc = sCanvas.text, .gfx_src = 1, .width = 64 };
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
    Draw("\x80\xa2\x02\x01\xa5\xa2"); /* nor does a colour change take it off its letter */
    CheckBar(60, 4, G_ALONE);
    assert(Pixel(61, 5) == G_MARK + 1 && Pixel(62, 5) == G_MARK + 1);
    Draw("A\xa2"); /* a line that starts in Latin keeps its order, with the script's own glyphs */
    assert(Pixel(4, 0) == 14 && Pixel(5, 0) == 0);
    CheckBar(9, 4, G_ALONE);
    Draw("\x80\x04\x15"
         "12\x04\x14"
         "34\xa2"); /* part of a number in cells of 8 pixels */
    assert(Pixel(38, 0) == 14 && Pixel(46, 0) == 14 && Pixel(54, 0) == 14 && Pixel(63, 0) == 14);
    CheckBar(38, 4, G_ALONE);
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
    InitToken(&token, (uintptr_t)"\x80\xa0\xa5\x02\x01\xa1\x02\x02\xa5"); /* the same with colours */
    code = GetCharacter(&token);
    assert(Port_RtlText_AppendUtf8(&token, text, sizeof(text), &length, code));
    assert(strcmp(text, "\xd9\x89\xd9\x8c\xd9\xa1\xd9\x8c") == 0);
    length = 0;
    assert(!Port_RtlText_AppendUtf8(&token, text, 8, &length, code) && length == 0);
}

/* Outlines: glyph n and the digits are a square, 64 units to the pixel. One
 * picture: two tiles of the ROM that show a square as well. */
enum { PICTURE = 0x1f000, OUTLINE_LINE = 13 };
static u32 AddOutlines(u32 fontSize) {
    u8* p = gRomData + FONT + (fontSize = (fontSize + 3) & ~3u);
    u16* words = (u16*)p;
    const u32 count = GLYPHS + 10, anchors = GLYPHS + 2, square = 16 + count * 8 + anchors * 8;
    static const u16 mesh[] = { 1, 4, 2, 0, 4, 0, 0, 64, 0, 64, 64, 0, 64, 0, 1, 2, 0, 2, 3 };
    const u32 rows = square + sizeof(mesh), table = (rows + 64 + 15) & ~15u;
    u32* picture = (u32*)(p + table);
    memcpy(p, "RTLOUTL\x01", 8);
    words[4] = 64, words[5] = OUTLINE_LINE * 64, words[6] = count, words[7] = table / 16;
    for (u32 i = 0; i < count; i++) {
        u16* entry = &words[8 + i * 4];
        entry[0] = i < 10 ? 0x130 + i : SHAPED(i - 10);
        entry[1] = i == 10 + G_MARK ? 0 : 5 * 64;
        entry[2] = square, entry[3] = 0;
    }
    for (u32 i = 0; i < anchors * 4; i++) /* marks: 2 pixels in, 8 up */
        words[8 + count * 4 + i] = i & 1 ? 8 * 64 : 2 * 64;
    memcpy(p + square, mesh, sizeof(mesh));
    memset(p + rows, 5, 64);
    *picture++ = 1, *picture++ = table + 8;   /* one picture */
    *picture++ = 2 | 1 << 16, *picture++ = 0; /* two tiles, one shape */
    for (u32 i = 0; i < 2; i++) {
        *picture++ = i * 8, *picture++ = i; /* x and y, number */
        *picture++ = PICTURE + i * 32, *picture++ = 0;
        for (u32 k = 0; k < 32; k++)
            gRomData[PICTURE + i * 32 + k] = k * 7 + i;
    }
    *picture++ = square, *picture++ = rows, *picture++ = 0; /* colour 5 in every row */
    memcpy(gRomData + FONT + 16, &fontSize, 4);
    return fontSize + (u8*)picture - p;
}

static bool Near(float a, float b) {
    return a > b - 0.02f && a < b + 0.02f;
}

/* The line that the canvas' first tile belongs to, after drawing. */
static const PortTextLine* DrawLine(const char* text) {
    PortTextLabel label;
    Draw(text);
    return Port_TextLayer_ReadLabel(sCanvas.text, &label) ? label.line : NULL;
}

static void CheckLayout(void) {
    const PortTextLine* line = DrawLine("\x80\xa1\xa2");
    PortTextLabel label;
    /* from the right edge of 64 pixels, with the font's own advances */
    assert(line != NULL && line->count == 2 && line->columns == 8);
    assert(Near(line->shapes[0].x, 59) && Near(line->shapes[1].x, 54) && Near(line->shapes[0].y, OUTLINE_LINE));
    assert(line->shapes[0].ink == 14);
    for (u32 i = 0; i < 16; i++) /* every tile knows its place in the line */
        assert(Port_TextLayer_ReadLabel(&sCanvas.text[i * 32], &label) && label.column == i / 2 && label.row == i % 2);
    /* a mark sits on its letter, a number keeps its own order */
    line = DrawLine("\x80\xa2\xa5"
                    "12\xa2");
    assert(line->count == 5 && Near(line->shapes[1].x, line->shapes[0].x + 2) && Near(line->shapes[1].y, 5));
    assert(Near(line->shapes[2].x, 49) && Near(line->shapes[3].x, 54) && Near(line->shapes[4].x, 44));
    /* a line that is too long is narrowed, and what follows a number stays in order */
    line = DrawLine("\x80\xa2\xa2\xa2\xa2\xa2\xa2\xa2\xa2\xa2\xa2\xa2"
                    "123\xa2\xa2\xa2");
    assert(line->count == 17 && Near(line->fit, 64.0f / 85));
    for (u32 i = 0; i < line->count; i++)
        assert(line->shapes[i].left > -0.5f && line->shapes[i].right < 64.5f && line->shapes[i].scaleX < 1.0f / 64);
    assert(line->shapes[11].x < line->shapes[13].x && line->shapes[14].x < line->shapes[11].x);
    assert(line->shapes[15].x < line->shapes[14].x);
    /* so is a left-to-right line, and only that one */
    line = DrawLine("1234567890123456"); /* 16 digits, 5 pixels each */
    assert(line->count == 16 && line->shapes[0].scaleX < 0.8f / 64);
    assert(line->shapes[15].right < 64.5f && line->shapes[15].x > 58 && line->shapes[15].x < 60);
    line = DrawLine("12");
    assert(Near(line->shapes[0].scaleX * 64, 1) && Near(line->shapes[1].x, 5));
    /* digits in cells of 8 pixels are measured as such */
    line = DrawLine("\x80\x04\x15"
                    "123456789012");
    assert(line->count == 12 && Near(line->fit, 64.0f / 96));
    for (u32 i = 0; i < line->count; i++)
        assert(line->shapes[i].left > -0.5f && line->shapes[i].right < 64.5f);
    /* and a number can start in such cells and go on without */
    line = DrawLine("\x80\x04\x15"
                    "12\x04\x14"
                    "34\xa2");
    assert(line->count == 5 && Near(line->shapes[0].x, 39.5f) && Near(line->shapes[1].x, 47.5f));
    assert(Near(line->shapes[2].x, 54) && Near(line->shapes[3].x, 59) && Near(line->shapes[4].x, 33));
    line = DrawLine("\x80"
                    "12\x04\x15"
                    "34\xa2"); /* or the other way round */
    assert(line->count == 5 && Near(line->shapes[0].x, 38) && Near(line->shapes[1].x, 43));
    assert(Near(line->shapes[2].x, 49.5f) && Near(line->shapes[3].x, 57.5f) && Near(line->shapes[4].x, 33));
    /* an open dialogue goes on with pixels when outlines are turned off */
    Draw("\x80\xa1");
    memcpy(gTextGfxBuffer, sCanvas.text, 0x200);
    Port_TextLayer_SetAvailable(false);
    for (u32 i = 0; i < 16; i++)
        assert(!Port_TextLayer_ReadLabel(&gTextGfxBuffer[i * 32], &label));
    assert(gTextGfxBuffer[7 * 0x40 + 12 * 4 + 1] >> 4 == 14); /* the square of the letter */
    Port_TextLayer_SetAvailable(true);
    /* for readers that do not know about labels */
    assert(Port_TextLayer_Flatten(sCanvas.text, 0x200) == 16);
    assert(!Port_TextLayer_ReadLabel(sCanvas.text, &label));
    Port_TextLayer_SetAvailable(false);
    CheckDrawing();
    Port_TextLayer_SetAvailable(true);
}

/* ---- the screen ---- */

static void SetIo(u32 at, u32 value) {
    gIoMem[at] = value, gIoMem[at + 1] = value >> 8;
}

/* The box of Draw at tile (2, 2) of background 0, and the picture as a sprite at (40, 80). */
static bool sOtherPicture;
static u32 sInks, sPaints; /* give the letters this many colours or paints */
static bool sChecks;       /* hide every other pixel behind background 1, and let each letter reach every row */
static void Crowd(void) {
    static u8 rows[64][64];
    PortTextLabel label;
    for (u32 i = 0; (sInks | sPaints) != 0 && Port_TextLayer_ReadLabel(sCanvas.text, &label) && i < label.line->count; i++) {
        label.line->shapes[i].ink = sInks != 0 ? i % sInks + 1 : 3;
        if (sPaints != 0)
            label.line->shapes[i].rowInks = memset(rows[i % sPaints], 3, 64);
        if (sChecks)
            label.line->shapes[i].top = 0, label.line->shapes[i].bottom = 16;
    }
}

static size_t Render(const char* text, const PortTextPatch** patches) {
    VirtuaPPUMode1GbaMemory memory = { gIoMem, gVram, gBgPltt, gObjPltt, gOamMem };
    bool on;
    memset(gVram, 0, sizeof(gVram));
    for (int i = 0; i < 128; i++)
        gOamMem[i * 4] = 0x200;
    for (int i = 0; i < 16; i++)
        gBgPltt[i] = i * 0x421, gObjPltt[i] = i << 5;
    memset(sTiles, 0, sizeof(sTiles)), memset(sMap, 0, sizeof(sMap));
    Draw(text);
    Crowd();
    memcpy(gVram + 32, sTiles, 0x400);
    for (int row = 0; row < 2; row++)
        memcpy(gVram + 0xf800 + (row + 2) * 64 + 4, &sMap[row * 32], 16);
    memcpy(gVram + 0x10000 + 20 * 32, gRomData + PICTURE, 64);
    gVram[0x10000 + 20 * 32 + 40] ^= sOtherPicture;
    gOamMem[0] = 80 | 1 << 14, gOamMem[1] = 40, gOamMem[2] = 20; /* 16 x 8 */
    SetIo(8, 0x1f00 | sChecks), SetIo(10, 0x1e08);
    for (int i = 0; sChecks && i < 0x400; i++)
        gVram[0xf000 + i * 2] = 1;
    for (int i = 0; sChecks && i < 32; i++)
        gVram[0x8020 + i] = i / 4 % 2 != 0 ? 0x10 : 0x01;
    virtuappu_mode1_bind_gba_memory(&memory);
    virtuappu_registers.mode = 1, virtuappu_registers.frame_width = 240,
    virtuappu_registers.frame_pitch = MODE1_GBA_WIDTH;
    on = Port_TextLayer_BeginFrame();
    if (on)
        Port_TextLayer_Render(NULL);
    else
        virtuappu_render_frame();
    Port_TextLayer_EndFrame();
    return on ? Port_TextLayer_GetPatches(patches) : 0;
}

static u32 ScreenPixel(int x, int y) {
    return virtuappu_frame_buffer[y * MODE1_GBA_WIDTH + x] & 0xffffff;
}

/* The screen is what the same video memory shows once all of its text is made of pixels. */
static void CheckAllPixels(void) {
    static u32 shown[160][240];
    for (int i = 0; i < 160 * 240; i++)
        shown[i / 240][i % 240] = ScreenPixel(i % 240, i / 240);
    Port_TextLayer_SetAvailable(false);
    assert(!Port_TextLayer_BeginFrame());
    virtuappu_render_frame();
    for (int i = 0; i < 160 * 240; i++)
        assert(shown[i / 240][i % 240] == ScreenPixel(i % 240, i / 240));
    Port_TextLayer_SetAvailable(true);
}

static void CheckScreen(void) {
    static const char text[] = "\x80\xa1\xa2";
    const PortTextPatch* patches;
    size_t count, i, letters = 0, pictures = 0;
    u32 paper;

    memset(gIoMem, 0, sizeof(gIoMem));
    SetIo(0, 0x1140); /* background 0 and sprites */
    count = Render(text, &patches);
    paper = ScreenPixel(17, 17);
    for (i = 0; i < count; i++) {
        const bool picture = patches[i].rowInks != NULL;
        letters += !picture, pictures += picture;
        assert(patches[i].originX == (picture ? 40 : 16) && patches[i].originY == (picture ? 80 : 16));
        assert(patches[i].color >> 24 == 0xff);
        assert(picture || (patches[i].color & 0xff) == (patches[i].color >> 8 & 0xff)); /* grey, as in the palette */
        assert(!picture || ((patches[i].color & 0xff00) != 0 && (patches[i].color & 0xff00ff) == 0)); /* green */
        assert(patches[i].left >= 16 && patches[i].right <= 80 && patches[i].top >= 16 && patches[i].bottom <= 88);
    }
    assert(letters != 0 && pictures != 0);
    for (int y = 16; y < 32; y++) /* the pixel letters are not underneath */
        for (int x = 16; x < 80; x++)
            assert(ScreenPixel(x, y) == paper);
    /* a window leaves half of the box */
    SetIo(0, 0x3140), SetIo(0x40, 75 << 8 | 240), SetIo(0x44, 160), SetIo(0x48, 0x3f), SetIo(0x4a, 0);
    count = Render(text, &patches);
    assert(count != 0);
    for (i = 0; i < count; i++)
        assert(patches[i].left >= 75);
    SetIo(0, 0x40); /* everything is off */
    assert(Render(text, &patches) == 0);
    /* a picture that is not quite the translation's stays as it is */
    SetIo(0, 0x1040);
    assert(Render("x", &patches) != 0);
    assert(ScreenPixel(42, 80) == ScreenPixel(120, 80));
    sOtherPicture = true;
    assert(Render("x", &patches) == 0 && ScreenPixel(42, 80) != ScreenPixel(120, 80));
    sOtherPicture = false;
    SetIo(0, 0x1140);
}

/* A text with more colours than can be told apart shows pixels, and only that text. */
static void CheckCrowded(void) {
    static const char plain[] = "\x80\xa2\xa2\xa2\xa2\xa2\xa2\xa2\xa2\xa2";
    static const char marked[] = "\x80\xa2\xa5\xa5\xa2\xa5\xa5\xa2\xa5\xa5\xa2\xa5\xa5\xa2\xa5\xa5\xa2\xa5\xa5\xa2\xa5\xa5\xa2\xa5\xa5\xa2\xa5\xa5";
    static const u32 cases[][3] = { { 6, 0, 1 }, { 7, 0, 0 }, { 0, 24, 1 }, { 0, 25, 0 } };
    const PortTextPatch* patches;

    for (u32 n = 0; n < ARRAY_COUNT(cases); n++) {
        size_t count, letters = 0, pictures = 0;
        bool pixels = false;
        sInks = cases[n][0], sPaints = cases[n][1];
        count = Render(sInks != 0 ? plain : marked, &patches);
        for (size_t i = 0; i < count; i++)
            patches[i].originY == 80 ? pictures++ : letters++;
        for (int i = 0; i < 64 * 16; i++)
            pixels |= ScreenPixel(16 + i % 64, 16 + i / 64) != ScreenPixel(16, 31);
        assert((letters != 0) == cases[n][2] && pixels != cases[n][2] && pictures != 0);
    }
    /* and so does the whole screen when its text falls into too many pieces */
    sInks = 0, sPaints = 24, sChecks = true;
    SetIo(0, 0x1340);
    assert(Render(marked, &patches) == 0);
    bool pixels = false;
    for (int i = 0; i < 64 * 16; i++)
        if ((i / 64 + i) % 2 != 0)
            pixels |= ScreenPixel(16 + i % 64, 16 + i / 64) != ScreenPixel(17, 100);
    assert(pixels);
    CheckAllPixels();
    sPaints = 0, sChecks = false;
    SetIo(0, 0x1140);
}

/* A letter that the outline section leaves out is drawn with its glyph. */
static void CheckMissing(void) {
    u32 start;
    memcpy(&start, gRomData + FONT + 16, 4);
    u16* entries = (u16*)(gRomData + FONT + start) + 8;
    const PortTextLine* line;
    for (int i = 0; i <= G_ALONE; i++) /* all shapes are alike */
        entries[(10 + i) * 4]--;
    Port_RtlText_Reset();
    line = DrawLine("\x80\xa1\xa2\xa5");
    assert(Port_TextLayer_IsOn() && line != NULL && line->count == 1);
    for (int x = 55; x < 59; x++) {
        const u8 pair = line->art[(x >> 3) * 0x40 + 12 * 4 + (x & 7) / 2];
        assert((x & 1 ? pair >> 4 : pair & 0xf) == G_ALONE % 13 + 1);
    }
    assert((line->art[7 * 0x40 + 5 * 4] & 0xf) == G_MARK + 1); /* and so is its mark */
    for (int i = 0; i <= G_ALONE; i++)
        entries[(10 + i) * 4]++;
    Port_RtlText_Reset();
}

/* The patches point to shapes that go away with the language. */
static void CheckLanguage(void) {
    const PortTextPatch* patches;
    memset(gIoMem, 0, sizeof(gIoMem));
    SetIo(0, 0x1040);
    assert(!Port_TextLayer_HasLines() && Render("x", &patches) != 0);
    gSaveHeader->language = 2;
    assert(!Port_TextLayer_BeginFrame() && Port_TextLayer_GetPatches(NULL) == 0);
    gSaveHeader->language = 1;
}

static void CheckOutlines(u32 fontSize) {
    const PortTextPatch* patches;
    u32 start, loaded = 0;
    u8* good = malloc(ROM_SIZE);
    Port_TextLayer_SetAvailable(true);
    assert(Port_RtlText_IsActive() && Port_TextLayer_IsOn() && Port_TextPictures_Any());
    CheckLanguage();
    CheckLayout();
    CheckScreen();
    CheckCrowded();
    CheckMissing();
    memcpy(good, gRomData, ROM_SIZE);
    memcpy(&start, gRomData + FONT + 16, 4);
    srand(3);
    for (int n = 0; n < 4000; n++) {
        memcpy(gRomData, good, ROM_SIZE);
        for (int i = rand() % 3; i >= 0; i--)
            gRomData[FONT + start + rand() % (fontSize - start)] = rand();
        Port_RtlText_Reset();
        Port_TextLayer_SetAvailable(true);
        loaded += Port_TextLayer_IsOn();
        for (size_t i = Render("\x80\xa0\xa5\xa1 \xa0\xa4\xa3 12 \xa2", &patches); i-- > 0;) {
            for (u32 k = 0; k < patches[i].count; k++) {
                const PortRtlOutline outline = Port_RtlOutline_Read(patches[i].shapes[k].shape);
                for (u32 t = 0; t < outline.triangleCount * 6; t += 2)
                    assert((outline.triangles[t] | outline.triangles[t + 1] << 8) < (int)outline.pointCount);
                assert(outline.triangles == NULL ||
                       outline.triangles + outline.triangleCount * 6 <= gRomData + FONT + fontSize);
            }
        }
    }
    assert(loaded > 1000 && loaded < 4000);
    memcpy(gRomData, good, ROM_SIZE);
    Port_RtlText_Reset();
    free(good);
    Port_TextLayer_SetAvailable(false);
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
    CheckChoice();
    CheckDrawing();
    CheckSpeech();
    CheckDamage(fontSize);
    fontSize = AddOutlines(fontSize);
    Install(TABLE, fontSize);
    CheckOutlines(fontSize);
    CheckShaping();
    CheckDrawing();
    gSaveHeader->language = 2; /* another language of the same ROM */
    CheckOff();
    gSaveHeader->language = 1;
    gRomData[TABLE - 16 + 7] = 2; /* a later version of the format */
    Port_RtlText_Reset();
    CheckOff();
    puts("PASS: right-to-left text");
    return 0;
}
