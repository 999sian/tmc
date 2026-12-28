#include "port_rtl_text.h"
#include "enemy.h" /* sub_080026C4 / sub_080026F2 */
#include "main.h"
#include "port_rom.h"
#include "port_rtl_outline.h"
#include "port_text_layer.h"
#include "region.h"
#include "save.h"
#include <string.h>

extern u32* gTranslations[];
extern void UnpackTextNibbles(void*, u8*);

/* File format, see docs/RTL-TEXT.md. */
enum {
    MARKER_SIZE = 16,
    FONT_HEADER_SIZE = 20,
    CELL_COLUMNS = 24,
    CELL_ROWS = 16,
    CELL_ROW_BYTES = CELL_COLUMNS / 2,
    CELL_BYTES = CELL_ROW_BYTES * CELL_ROWS,
};
static const u8 sMarkerMagic[8] = { 'P', 'I', 'C', 'O', 'R', 'T', 'L', 1 };
static const u8 sFontMagic[8] = { 'R', 'T', 'L', 'F', 'O', 'N', 'T', 1 };

enum { JOIN_NONE, JOIN_PREVIOUS, JOIN_BOTH };

/* Codes after the letters and symbols. */
enum {
    EXTRA_JOINER,     /* a stroke that joins on both sides (tatweel) */
    EXTRA_MARK_ABOVE, /* takes no width, drawn over the letter before it */
    EXTRA_MARK_BELOW,
    EXTRA_KIND_COUNT,
    EXTRA_MAX = 15, /* Token.rtlMark0/1 */
};
/* Most marks drawn on one letter. */
enum { MARK_LIMIT = 4 };

enum {
    BANK_ASCII = 1,
    BANK_ICON = 3,
    BANK_OUTLINED = 8,
    BANK_RTL = PORT_RTL_BANK_FIRST, /* glyph of the patch's font */
    BANK_RTL_OUTLINED,
    BANK_MIRRORED_ICON,
    ICON_CHOICE_ARROW = 0x301,
    COMMAND_FIXED_WIDTH = 0xb,
    COMMAND_CHOICE = 0xc,
};

/* Longest look-ahead, in characters. A line is at most 240 pixels wide. */
enum { SCAN_LIMIT = 1024 };

static struct {
    const u32* table;
    bool known;
    bool active;
    u8 firstLetter;
    u8 letterCount;
    u8 symbolCount;
    u8 lineMark;
    u8 ligatureCount;
    u8 extraCount;
    u32 glyphCount;
    const u8* letters;    /* { first glyph, join } */
    const u8* symbols;    /* { glyph } */
    const u8* ligatures;  /* { first letter, second letter, glyph, 0 } */
    const u8* extras;     /* { glyph, kind, height, 0 } */
    const u8* codepoints; /* { u16, u16 } */
    const u8* widths[2];  /* normal, outlined */
    const u8* cells[2];
    const u8* anchors[2]; /* { centre above * 2, row above, centre below * 2, row below } */
} sFont;

static u32 Read16(const u8* p) {
    return p[0] | p[1] << 8;
}

static u32 Read32(const u8* p) {
    return Read16(p) | Read16(p + 2) << 16;
}

static bool IsLetterByte(u32 byte) {
    return byte >= sFont.firstLetter && byte < (u32)sFont.firstLetter + sFont.letterCount;
}

static u32 CodeCount(void) {
    return sFont.letterCount + sFont.symbolCount + sFont.extraCount;
}

/* The extra behind a byte, or NULL. */
static const u8* FindExtra(u32 byte) {
    const u32 first = sFont.firstLetter + sFont.letterCount + sFont.symbolCount;
    return byte >= first && byte < first + sFont.extraCount ? &sFont.extras[(byte - first) * 4] : NULL;
}

/* 1-based number of the mark behind a byte, or 0. */
static u32 MarkNumber(u32 byte) {
    const u8* extra = FindExtra(byte);
    return extra != NULL && extra[1] != EXTRA_JOINER ? (u32)(extra - sFont.extras) / 4 + 1 : 0;
}

static bool FontIsValid(void) {
    u32 i;
    const u32 codes = CodeCount();

    if (sFont.firstLetter < 0x80 || sFont.firstLetter + codes > 0x100 || sFont.lineMark < 0x80 ||
        (sFont.lineMark >= sFont.firstLetter && sFont.lineMark < sFont.firstLetter + codes)) {
        return false;
    }
    for (i = 0; i < sFont.letterCount; i++) {
        static const u8 formCount[] = { [JOIN_NONE] = 1, [JOIN_PREVIOUS] = 2, [JOIN_BOTH] = 4 };
        const u8* letter = &sFont.letters[i * 2];
        if (letter[1] > JOIN_BOTH || letter[0] + formCount[letter[1]] > sFont.glyphCount) {
            return false;
        }
    }
    for (i = 0; i < sFont.symbolCount; i++) {
        if (sFont.symbols[i] >= sFont.glyphCount) {
            return false;
        }
    }
    for (i = 0; i < sFont.ligatureCount; i++) {
        const u8* ligature = &sFont.ligatures[i * 4];
        if (!IsLetterByte(ligature[0]) || !IsLetterByte(ligature[1]) || ligature[2] + 2u > sFont.glyphCount) {
            return false;
        }
    }
    for (i = 0; i < sFont.extraCount; i++) {
        const u8* extra = &sFont.extras[i * 4];
        if (extra[0] >= sFont.glyphCount || extra[1] >= EXTRA_KIND_COUNT || extra[2] > CELL_ROWS) {
            return false;
        }
    }
    for (i = 0; i < sFont.glyphCount; i++) {
        if (sFont.widths[0][i] > CELL_COLUMNS || sFont.widths[1][i] > CELL_COLUMNS - 2) {
            return false;
        }
    }
    return true;
}

/* The marker sits right before the string table, so it belongs to that table
 * and cannot be left behind by a patch that installs another one. */
static bool LoadFont(const u32* table) {
    const uintptr_t rom = (uintptr_t)gRomData;
    const uintptr_t address = (uintptr_t)table;
    const u8* marker;
    const u8* font;
    const u8* p;
    u32 offset, size, needed, anchorCount;

    if (gRomData == NULL || address < rom + MARKER_SIZE || address >= rom + gRomSize) {
        return false;
    }
    marker = (const u8*)table - MARKER_SIZE;
    if (memcmp(marker, sMarkerMagic, sizeof(sMarkerMagic)) != 0) {
        return false;
    }
    offset = Read32(marker + 8) - 0x08000000u;
    size = Read32(marker + 12);
    if (offset >= gRomSize || size > gRomSize - offset || size < FONT_HEADER_SIZE) {
        return false;
    }
    font = gRomData + offset;
    if (memcmp(font, sFontMagic, sizeof(sFontMagic)) != 0) {
        return false;
    }
    sFont.firstLetter = font[8];
    sFont.letterCount = font[9];
    sFont.symbolCount = font[10];
    sFont.lineMark = font[11];
    sFont.glyphCount = Read16(font + 12);
    sFont.ligatureCount = font[14];
    sFont.extraCount = font[15];
    if (sFont.glyphCount == 0 || sFont.glyphCount > 0x100 || sFont.extraCount > EXTRA_MAX) {
        return false;
    }
    needed = FONT_HEADER_SIZE + sFont.letterCount * 2 + sFont.symbolCount + sFont.ligatureCount * 4 +
             sFont.glyphCount * (4 + 2 + 2 * CELL_BYTES);
    anchorCount = sFont.extraCount != 0 ? sFont.glyphCount + sFont.ligatureCount * 2 : 0;
    needed += sFont.extraCount * 4 + anchorCount * 8;
    if (needed > size) {
        return false;
    }
    p = font + FONT_HEADER_SIZE;
    sFont.letters = p;
    p += sFont.letterCount * 2;
    sFont.symbols = p;
    p += sFont.symbolCount;
    sFont.ligatures = p;
    p += sFont.ligatureCount * 4;
    sFont.extras = p;
    p += sFont.extraCount * 4;
    sFont.codepoints = p;
    p += sFont.glyphCount * 4;
    sFont.widths[0] = p;
    p += sFont.glyphCount;
    sFont.widths[1] = p;
    p += sFont.glyphCount;
    sFont.cells[0] = p;
    p += sFont.glyphCount * CELL_BYTES;
    sFont.cells[1] = p;
    p += sFont.glyphCount * CELL_BYTES;
    sFont.anchors[0] = p;
    sFont.anchors[1] = p + anchorCount * 4;
    if (!FontIsValid()) {
        return false;
    }
    /* Optional, and the 12-pixel letters do without it. */
    offset = Read32(font + 16);
    if (offset >= needed && offset < size) {
        if (Port_RtlOutline_Load(font + offset, size - offset, sFont.glyphCount + sFont.ligatureCount * 2)) {
            Port_TextPictures_Load(font + offset, size - offset, gRomData, gRomSize);
        }
    }
    return true;
}

void Port_RtlText_Reset(void) {
    memset(&sFont, 0, sizeof(sFont));
    Port_RtlOutline_Unload();
    Port_TextPictures_Unload();
    Port_TextLayer_Reset();
}

bool Port_RtlText_IsActive(void) {
    const u32* table;
    u32 language = gSaveHeader->language;

    /* Same fallback as sub_0805EEB4. */
    if (language >= RegionLanguageSlotCount() || gTranslations[language] == NULL) {
        language = RegionDefaultLanguage();
        if (language >= RegionLanguageSlotCount()) {
            return false;
        }
    }
    table = gTranslations[language];
    if (!sFont.known || table != sFont.table) {
        Port_RtlOutline_Unload();
        Port_TextPictures_Unload();
        sFont.active = LoadFont(table);
        sFont.table = table;
        sFont.known = true;
    }
    return sFont.active;
}

const u8* Port_RtlText_GetMarker(void) {
    return Port_RtlText_IsActive() ? (const u8*)sFont.table - MARKER_SIZE : NULL;
}

bool Port_RtlText_IsScriptCode(u32 byte) {
    return byte >= sFont.firstLetter && byte < sFont.firstLetter + CodeCount();
}

u8 Port_RtlText_GetLineMark(void) {
    return sFont.lineMark;
}

/* ---- reading ---- */

/* The byte behind a character that belongs to the patch's font, or 0. */
static u32 RtlByte(u32 code) {
    const u32 bank = code >> 8;
    const u32 byte = code & 0xff;

    if (bank != BANK_ASCII && bank != BANK_OUTLINED) {
        return 0;
    }
    if (byte == sFont.lineMark || (byte >= sFont.firstLetter && byte < sFont.firstLetter + CodeCount())) {
        return byte;
    }
    return 0;
}

static u32 LetterJoin(u32 byte) {
    const u8* extra;

    if (IsLetterByte(byte)) {
        return sFont.letters[(byte - sFont.firstLetter) * 2 + 1];
    }
    extra = FindExtra(byte);
    return extra != NULL && extra[1] == EXTRA_JOINER ? JOIN_BOTH : JOIN_NONE;
}

/* A command that prints nothing, so letters keep joining across it. */
static bool IsSilentCommand(u32 code) {
    return code >= 2 && code < 0x100 && code != COMMAND_CHOICE;
}

static const u8* FindLigature(u32 first, u32 second) {
    u32 i;
    for (i = 0; i < sFont.ligatureCount; i++) {
        const u8* ligature = &sFont.ligatures[i * 4];
        if (ligature[0] == first && ligature[1] == second) {
            return ligature;
        }
    }
    return NULL;
}

/* The next mark of the letter just read from `ahead`, or 0. Commands in between
 * print nothing. After a ligature that was split by a command, the marks start
 * behind its second letter, which is still to come. */
static u32 NextMark(Token* ahead) {
    u32 i;

    for (i = 0; i < SCAN_LIMIT; i++) {
        const u32 code = GetCharacterRaw(ahead);
        const u32 mark = MarkNumber(RtlByte(code));
        if (code < 2) { /* end of text or line */
            return 0;
        }
        if (IsSilentCommand(code) || (mark != 0 && ahead->rtlSkip)) {
            continue;
        }
        if (mark != 0 || !ahead->rtlSkip) {
            return mark;
        }
        ahead->rtlSkip = 0;
    }
    return 0;
}

static u32 ShapeLetter(Token* token, u32 byte) {
    const u32 join = LetterJoin(byte);
    const u32 joinedToPrevious = join != JOIN_NONE && token->rtlJoin;
    u32 glyph, code, next, mark, i, markCount = 0;
    u32 marks[2] = { 0, 0 };
    bool split = false;
    const u8* ligature;
    Token ahead = *token;

    /* A mark on the first letter does not break a ligature, and neither does a command. */
    for (i = 0; i < SCAN_LIMIT && markCount <= MARK_LIMIT; i++) {
        code = GetCharacterRaw(&ahead);
        if (IsSilentCommand(code)) {
            split = true;
            continue;
        }
        mark = MarkNumber(RtlByte(code));
        if (mark == 0) {
            break;
        }
        if (markCount < ARRAY_COUNT(marks)) {
            marks[markCount] = mark;
        }
        markCount++;
    }
    next = RtlByte(code);
    ligature = next != 0 ? FindLigature(byte, next) : NULL;
    if (ligature != NULL) {
        if (split) { /* the command still has to be read; the second letter is left out then */
            token->rtlSkip = 1;
        } else {
            *token = ahead;
        }
        token->rtlMark0 = marks[0];
        token->rtlMark1 = marks[1];
        token->rtlJoin = LetterJoin(next) == JOIN_BOTH;
        return ligature[2] + joinedToPrevious;
    }

    glyph = sFont.letters[(byte - sFont.firstLetter) * 2] + joinedToPrevious;
    if (join == JOIN_BOTH) {
        ahead = *token;
        code = GetCharacterRaw(&ahead);
        for (i = 0; i < SCAN_LIMIT && (IsSilentCommand(code) || MarkNumber(RtlByte(code)) != 0); i++) {
            code = GetCharacterRaw(&ahead);
        }
        if (LetterJoin(RtlByte(code)) != JOIN_NONE) {
            glyph += 2;
        }
    }
    token->rtlJoin = join == JOIN_BOTH;
    return glyph;
}

u32 Port_RtlText_GetCharacter(Token* token) {
    u32 code, byte, glyph;

    for (;;) {
        code = GetCharacterRaw(token);
        if (code < 2) { /* end of text or line */
            token->rtl = 0;
            token->rtlJoin = 0;
            token->rtlInRun = 0;
            token->rtlSkip = 0;
            return code;
        }
        if (code < 0x100) {
            if (code == COMMAND_CHOICE) {
                token->rtlJoin = 0;
            }
            return code;
        }
        byte = RtlByte(code);
        if (token->rtlSkip && IsLetterByte(byte)) {
            token->rtlSkip = 0;
            continue;
        }
        if (byte == sFont.lineMark) {
            token->rtl = 1;
            token->extended = 0;
        } else if (MarkNumber(byte) == 0) { /* marks are handled with the letter before them */
            break;
        }
    }
    token->rtlMark0 = token->rtlMark1 = 0;

    if (byte == 0) {
        token->rtlJoin = 0;
        if (token->rtl) {
            const u32 bank = code >> 8;
            const u32 low = code & 0xff;
            if (bank == BANK_ASCII || bank == BANK_OUTLINED) {
                if (low == '(') {
                    code = bank << 8 | ')';
                } else if (low == ')') {
                    code = bank << 8 | '(';
                }
            } else if (code == ICON_CHOICE_ARROW) {
                code = BANK_MIRRORED_ICON << 8 | low;
            }
            token->extended = code;
        }
        return code;
    }

    token->rtl = 1;
    if (IsLetterByte(byte)) {
        glyph = ShapeLetter(token, byte);
    } else if (FindExtra(byte) != NULL) {
        glyph = FindExtra(byte)[0];
        token->rtlJoin = 1;
    } else {
        glyph = sFont.symbols[byte - sFont.firstLetter - sFont.letterCount];
        token->rtlJoin = 0;
    }
    code = (token->unk05 == 1 ? BANK_RTL_OUTLINED : BANK_RTL) << 8 | glyph;
    token->extended = code;
    return code;
}

bool Port_RtlText_StringIsRtl(u32 textIndex) {
    Token token;
    u32 i;

    if (!Port_RtlText_IsActive()) {
        return false;
    }
    InitToken(&token, textIndex);
    for (i = 0; i < SCAN_LIMIT; i++) {
        if (Port_RtlText_GetCharacter(&token) == 0) {
            return false;
        }
        if (token.rtl) {
            return true;
        }
    }
    return false;
}

bool Port_RtlText_ChoiceIsRtl(u32 textIndex) {
    Token token;
    u32 code, i;
    bool rtl;

    if (!Port_RtlText_IsActive()) {
        return false;
    }
    InitToken(&token, textIndex);
    rtl = Port_RtlText_LineIsRtl(&token);
    for (i = 0; i < SCAN_LIMIT && (code = Port_RtlText_GetCharacter(&token)) != 0; i++) {
        if (code == 1) {
            rtl = Port_RtlText_LineIsRtl(&token);
        } else if (code == ICON_CHOICE_ARROW || code == (BANK_MIRRORED_ICON << 8 | (ICON_CHOICE_ARROW & 0xff))) {
            return rtl;
        }
    }
    return Port_RtlText_StringIsRtl(textIndex); /* no arrow is shown */
}

/* ---- measuring ---- */

u32 Port_RtlText_ShapedWidth(u32 code) {
    const u32 glyph = code & 0xff;

    if (code >> 8 == BANK_MIRRORED_ICON) {
        return 8;
    }
    return glyph < sFont.glyphCount ? sFont.widths[code >> 8 == BANK_RTL_OUTLINED][glyph] : 0;
}

/* Width of a retail glyph half: its first row is 15 outside the glyph. */
static u32 RetailWidth(u32 row) {
    u32 i = 0, start;

    while (i < 8 && (row >> (i * 4) & 0xf) == 0xf) {
        i++;
    }
    start = i;
    while (i < 8 && (row >> (i * 4) & 0xf) != 0xf) {
        i++;
    }
    return i - start;
}

static s32 GlyphWidth(u32 code, bool fixed) {
    const u32 bank = code >> 8;
    u32 width;

    if (Port_RtlText_IsShaped(code)) {
        return Port_RtlText_ShapedWidth(code);
    }
    if (fixed) {
        width = bank >= 5 ? 16 : 8;
    } else {
        const u32* glyph = sub_0805F25C(code);
        width = RetailWidth(glyph[0]);
        if (bank > 4) {
            width += RetailWidth(glyph[0x10]);
        }
    }
    if (bank == BANK_OUTLINED && width > 1) {
        width--; /* outlined glyphs share a column */
    }
    return width;
}

typedef enum { KIND_OTHER, KIND_DIGIT, KIND_LATIN, KIND_SEPARATOR, KIND_PERCENT } CharacterKind;

static CharacterKind Classify(u32 code) {
    const u32 bank = code >> 8;
    const u32 byte = code & 0xff;

    if (code == (BANK_ICON << 8 | 0x12)) {
        return KIND_PERCENT;
    }
    if (bank != BANK_ASCII && bank != BANK_OUTLINED) {
        return KIND_OTHER;
    }
    if (byte == '%') {
        return KIND_PERCENT;
    }
    if (byte >= '0' && byte <= '9') {
        return KIND_DIGIT;
    }
    if ((byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z') || byte >= 0xc0) {
        return KIND_LATIN;
    }
    if (byte == '.' || byte == ',' || byte == ':') {
        return KIND_SEPARATOR;
    }
    return KIND_OTHER;
}

bool Port_RtlText_LineIsRtl(const Token* token) {
    Token ahead;
    u32 code, i;

    if (!Port_RtlText_IsActive()) {
        return false;
    }
    ahead = *token;
    /* The first letter decides. Icons, digits and spaces before it do not: the
     * game puts an icon in front of an area name, for instance. */
    for (i = 0; i < SCAN_LIMIT; i++) {
        code = Port_RtlText_GetCharacter(&ahead);
        if (ahead.rtl) {
            return true;
        }
        if (code < 2 || Classify(code) == KIND_LATIN) {
            return false;
        }
    }
    return false;
}

/* Width of the left-to-right run (a number or Latin words) that starts with
 * `code`. Spaces and punctuation count only when the run goes on after them. */
static s32 RunWidth(const Token* token, u32 code, bool fixed, s32 (*widthOf)(u32 code, bool fixed)) {
    Token ahead = *token;
    CharacterKind kind = Classify(code);
    bool latin = kind == KIND_LATIN;
    bool separator = false;
    s32 width = widthOf(code, fixed);
    s32 pendingWidth = 0;
    u32 pending = 0, i;

    for (i = 0; i < SCAN_LIMIT; i++) {
        code = Port_RtlText_GetCharacter(&ahead);
        if (IsSilentCommand(code)) {
            if (code == COMMAND_FIXED_WIDTH) {
                fixed = ahead.param != 0;
            }
            continue;
        }
        if (code < 0x100 || Port_RtlText_IsShaped(code)) {
            break;
        }
        kind = Classify(code);
        pendingWidth += widthOf(code, fixed);
        if (kind == KIND_DIGIT || kind == KIND_LATIN) {
            if (!latin && pending != 0 && !(kind == KIND_DIGIT && pending == 1 && separator)) {
                break; /* two numbers in a row are two runs */
            }
            latin |= kind == KIND_LATIN;
            width += pendingWidth;
            pendingWidth = pending = 0;
            separator = false;
        } else if (kind == KIND_PERCENT && pending == 0) {
            width += pendingWidth;
            pendingWidth = 0;
            if (!latin) {
                break;
            }
        } else {
            pending++;
            separator = kind == KIND_SEPARATOR;
            if (!latin && !separator) {
                break;
            }
        }
    }
    return width;
}

/* ---- outlines ---- */

/* With outlines a line is laid out with the font's own advances, in units, and
 * its letters go to the text layer (port_text_layer.h). The canvas pen follows
 * in whole pixels. Characters without an outline, such as icons, keep their
 * pixels: they are drawn into the line's art. */

/* An outlined heading has a rim around its letters: `code` | RIM is its mesh. */
enum { RIM = 0x4000, RIM_PIXELS = 1 };

/* Left-to-right lines sit this much lower, like the 12-pixel Latin letters. */
enum { LATIN_DROP = 2 };

/* True while the original code draws into a line's art. */
static bool sDrawingArt;

static bool FindOutline(u32 code, bool rim, s32* advance, const u8** shape) {
    const u32 bank = code >> 8;
    const u32 low = code & 0xff;

    if (bank == 0) {
        if (low < ' ') {
            return false; /* cursor pictures */
        }
        code = BANK_ASCII << 8 | low;
    } else if (bank == BANK_OUTLINED) {
        code = BANK_ASCII << 8 | low;
    } else if (bank == BANK_RTL_OUTLINED) {
        code = BANK_RTL << 8 | low;
    }
    return Port_RtlOutline_Find(rim ? code | RIM : code, advance, shape);
}

static bool IsRimmed(u32 code) {
    return code >> 8 == BANK_OUTLINED || code >> 8 == BANK_RTL_OUTLINED;
}

/* A line is 16 pixels high. The rim needs some of them, so rimmed letters are a little smaller. */
static s32 Sized(u32 code, s32 units) {
    return IsRimmed(code) ? units * 9 / 10 : units;
}

/* Outline units from the top of a line down to its baseline. */
static s32 Baseline(u32 code) {
    const s32 baseline = Port_RtlOutline_Baseline();
    return IsRimmed(code) ? baseline - (s32)Port_RtlOutline_Units() * 5 / 16 : baseline;
}

/* Width in outline units. */
static s32 Advance(u32 code, bool fixed) {
    const s32 units = Port_RtlOutline_Units();
    const u8* shape;
    s32 advance;

    if (!FindOutline(code, false, &advance, &shape)) {
        return GlyphWidth(code, fixed) * units;
    }
    return fixed && (code >> 8 <= BANK_ICON || code >> 8 == BANK_OUTLINED) ? 8 * units : Sized(code, advance);
}

static u32 RoundUp(s32 pen) {
    const s32 units = Port_RtlOutline_Units();
    return (pen + units - 1) / units;
}

bool Port_RtlText_AddWidth(u32 code, bool fixed, u32* pixels, u32* rest) {
    s32 total;

    if (!Port_TextLayer_IsOn()) {
        return false;
    }
    total = (*rest & ~PORT_RTL_WIDTH_RIM) + Advance(code, fixed);
    *pixels += total / Port_RtlOutline_Units();
    *rest = total % Port_RtlOutline_Units() | (*rest & PORT_RTL_WIDTH_RIM) | (IsRimmed(code) ? PORT_RTL_WIDTH_RIM : 0);
    return true;
}

u32 Port_RtlText_WidthRest(u32 rest) {
    return ((rest & ~PORT_RTL_WIDTH_RIM) != 0) + (rest & PORT_RTL_WIDTH_RIM ? 2 * RIM_PIXELS : 0);
}

static u8 Ink(const WStruct* canvas, u32 pixel) {
    return Port_Text_GetColorTable(canvas)[pixel] & 0xf;
}

/* Adds a letter or mark whose origin is at (x, y), in units from the line's top left corner. */
static PortTextShape* AddShape(PortTextLine* line, const WStruct* canvas, u32 code, s32 x, s32 y, float stretch) {
    const float pixel = 1.0f / Port_RtlOutline_Units();
    const float size = Sized(code, 0x1000) / 4096.0f;
    const u8* shape;
    s32 advance;

    if (IsRimmed(code) && FindOutline(code, true, &advance, &shape)) {
        Port_TextLayer_Add(line, shape, x * pixel, y * pixel, stretch * size * pixel, size * pixel, Ink(canvas, 1), 0);
    }
    if (!FindOutline(code, false, &advance, &shape)) {
        return NULL;
    }
    return Port_TextLayer_Add(line, shape, x * pixel, y * pixel, stretch * size * pixel, size * pixel, Ink(canvas, 14),
                              1);
}

/* How far the ink of a line's first letter reaches past its right end, in outline units. */
static s32 Overhang(u32 code, s32 advance) {
    PortRtlOutline outline;
    const u8* shape;
    s32 width, x, y, right = 0;
    u32 i;

    if (!FindOutline(code, IsRimmed(code), &width, &shape)) {
        return 0;
    }
    outline = Port_RtlOutline_Read(shape);
    for (i = 0; i < outline.pointCount; i++) {
        Port_RtlOutline_Point(&outline, i, &x, &y);
        right = x > right ? x : right;
    }
    right = Sized(code, right) + 1 - advance - (IsRimmed(code) ? RIM_PIXELS * (s32)Port_RtlOutline_Units() : 0);
    return right > 0 ? right : 0;
}

/* The marks that belong to `code`, whose left end is at `x`. */
static void AddMarks(const Token* token, PortTextLine* line, const WStruct* canvas, u32 code, s32 x, float fit) {
    const u32 bank = code >> 8;
    const u32 glyph = code & 0xff;
    u32 numbers[2 + MARK_LIMIT], anchor = glyph, count = 0, own, number, i;
    float edge[2] = { 0, 0 }; /* where the last mark above ends, and the last one below */
    bool used[2] = { false, false };
    Token ahead = *token;

    if (sFont.extraCount == 0) {
        return;
    }
    if (token->rtlMark0 != 0) {
        numbers[count++] = token->rtlMark0;
    }
    if (token->rtlMark1 != 0) {
        numbers[count++] = token->rtlMark1;
    }
    own = count;
    for (i = 0; i < MARK_LIMIT && (number = NextMark(&ahead)) != 0; i++) {
        numbers[count++] = number;
    }
    for (i = 0; i < count; i++) {
        const u8* extra = &sFont.extras[(numbers[i] - 1) * 4];
        const u32 below = extra[1] == EXTRA_MARK_BELOW;
        const u16 first = line->count;
        PortTextShape* shape;
        s32 anchorX, anchorY;
        float shift = 0;

        if (i == own) { /* marks after a ligature belong to its second letter */
            u32 k;
            for (k = 0; k < sFont.ligatureCount * 2u; k++) {
                if (sFont.ligatures[k / 2 * 4 + 2] + (k & 1) == glyph) {
                    anchor = sFont.glyphCount + k;
                    used[0] = used[1] = false;
                    break;
                }
            }
        }
        if (!Port_RtlOutline_GetAnchor(anchor, below, &anchorX, &anchorY)) {
            continue;
        }
        shape = AddShape(line, canvas, bank << 8 | extra[0], x + Sized(code, anchorX) * fit,
                         Baseline(code) - Sized(code, anchorY), fit);
        if (shape == NULL) {
            continue;
        }
        if (used[below]) { /* stack it on the one before */
            shift = below ? edge[1] + 0.5f - shape->top : edge[0] - 0.5f - shape->bottom;
        }
        /* and stay on the line */
        if (shape->top + shift < 0) {
            shift = -shape->top;
        } else if (shape->bottom + shift > TEXT_LINE_HEIGHT) {
            shift = TEXT_LINE_HEIGHT - shape->bottom;
        }
        used[below] = true;
        edge[below] = below ? shape->bottom + shift : shape->top + shift;
        for (number = first; number < line->count; number++) {
            line->shapes[number].y += shift;
            Port_TextLayer_Bounds(&line->shapes[number]);
        }
    }
}

/* The line under canvas pixel `left`, made if need be. It reaches up to pixel `end`.
 * A pen that went back writes over what is there, so that is a new line too. */
static PortTextLine* OpenLine(WStruct* canvas, u32 left, u32 end) {
    int first;
    PortTextLine* line = Port_TextLayer_Find(canvas->unk8, left >> 3, &first);

    if (line == NULL || (line->canvasPen != 0xffff && canvas->unk6 < line->canvasPen)) {
        line = Port_TextLayer_Open(canvas->unk8, left >> 3, (end + 7) >> 3);
        if (line != NULL) {
            line->firstColumn = left >> 3;
        }
    } else {
        line->firstColumn = first; /* the game may have copied it elsewhere */
    }
    return line;
}

/* The exact pen. The game moves its own pen to make room for a choice arrow, for instance. */
static s32 SyncPen(PortTextLine* line, const WStruct* canvas) {
    const s32 units = Port_RtlOutline_Units();

    if (line->canvasPen == 0xffff) {
        line->pen = canvas->unk6 * units;
    } else {
        line->pen += (canvas->unk6 - line->canvasPen) * units;
    }
    line->canvasPen = canvas->unk6;
    return line->pen;
}

static u32 MovePen(PortTextLine* line, WStruct* canvas, u32 code, s32 pen) {
    const u32 old = canvas->unk6;
    u32 pixels = RoundUp(pen) + (IsRimmed(code) ? 2 * RIM_PIXELS : 0);

    if (pixels > canvas->unk4) {
        pixels = canvas->unk4;
    }
    line->pen = pen;
    canvas->unk6 = line->canvasPen = pixels;
    return pixels > old ? pixels - old : 0;
}

/* The canvas as the original code should see it to draw into the line's art. */
static u8* BeginArt(PortTextLine* line, WStruct* canvas) {
    u8* tiles = canvas->unk8;
    canvas->unk8 = line->art - line->firstColumn * 2 * TEXT_TILE_SIZE;
    sDrawingArt = true;
    return tiles;
}

static void EndArt(WStruct* canvas, u8* tiles) {
    canvas->unk8 = tiles;
    sDrawingArt = false;
}

static s32 FloorDivide(s32 value, s32 by) {
    return value >= 0 ? value / by : -((by - 1 - value) / by);
}

/* The original letters bring their own paper, and some canvases are not cleared first. */
static void FillPaper(PortTextLine* line, const WStruct* canvas, u32 from, u32 end) {
    const u8 paper = Ink(canvas, 0);
    u32 x, y;

    for (x = from - line->firstColumn * 8; x < end - line->firstColumn * 8 && x < line->columns * 8u; x++) {
        for (y = 0; y < TEXT_LINE_HEIGHT; y++) {
            u8* pair = &line->art[(x >> 3) * 2 * TEXT_TILE_SIZE + y * 4 + ((x & 7) >> 1)];
            *pair = x & 1 ? (*pair & 0x0f) | paper << 4 : (*pair & 0xf0) | paper;
        }
    }
}

/* Centres a letter in a fixed cell. Returns how much to narrow one that is too wide. */
static float FitCell(s32 advance, s32 cell, s32* offset) {
    if (advance > cell) {
        *offset = 0;
        return (float)cell / advance;
    }
    *offset = (cell - advance) / 2;
    return 1;
}

/* Below 1 while a left-to-right line that is too long for its box is drawn. */
static float sLatinFit = 1;

void Port_RtlText_FitLatin(u32 width, u32 room) {
    sLatinFit = Port_TextLayer_IsOn() && width > room && room > 1 ? (float)(room - 1) / width : 1;
}

bool Port_RtlText_DrawSmooth(u32 code, WStruct* canvas, u32* moved) {
    PortTextLine* line;
    const u8* shape;
    s32 advance, pen, offset = 0, width;
    float stretch = 1;
    int first;
    const bool fixed = canvas->unk1 != 0;

    if (sDrawingArt || !Port_TextLayer_IsOn()) {
        return false;
    }
    *moved = 0;
    if (canvas->unk6 >= canvas->unk4) {
        return true;
    }
    if (!FindOutline(code, false, &advance, &shape)) {
        u8* tiles = canvas->unk8;
        line = Port_TextLayer_Find(tiles, canvas->unk6 >> 3, &first);
        if (line == NULL) {
            return false; /* plain pixels on a plain canvas */
        }
        line = OpenLine(canvas, canvas->unk6, canvas->unk4);
        if (line == NULL) {
            return false;
        }
        pen = SyncPen(line, canvas);
        BeginArt(line, canvas);
        *moved = sub_0805F7DC(code, canvas);
        EndArt(canvas, tiles);
        line->pen = pen + *moved * Port_RtlOutline_Units();
        line->canvasPen = canvas->unk6;
        Port_TextLayer_Label(line, tiles, line->firstColumn);
        return true;
    }
    line = OpenLine(canvas, canvas->unk6, canvas->unk4);
    if (line == NULL) {
        return false;
    }
    pen = SyncPen(line, canvas);
    width = Advance(code, fixed);
    if (fixed && width != advance) {
        stretch = FitCell(Sized(code, advance), width, &offset);
    }
    stretch *= sLatinFit;
    offset *= sLatinFit;
    width *= sLatinFit;
    if (IsRimmed(code)) {
        offset += RIM_PIXELS * Port_RtlOutline_Units();
    }
    AddShape(line, canvas, code, pen + offset - line->firstColumn * 8 * (s32)Port_RtlOutline_Units(),
             Baseline(code) + LATIN_DROP * (s32)Port_RtlOutline_Units(), stretch);
    first = canvas->unk6;
    *moved = MovePen(line, canvas, code, pen + width);
    FillPaper(line, canvas, first, canvas->unk6);
    Port_TextLayer_Label(line, canvas->unk8, line->firstColumn);
    return true;
}

/* Width of what is left of the line, in pixels. Unlike GetFontStrWith it can
 * start inside text of a fixed width. */
static u32 RestWidth(const Token* token, bool fixed) {
    Token ahead = *token;
    u32 rest = 0, pixels = 0, code, i;

    for (i = 0; i < SCAN_LIMIT && (code = Port_RtlText_GetCharacter(&ahead)) > 1; i++) {
        if (code == COMMAND_FIXED_WIDTH) {
            fixed = ahead.param != 0;
        } else if (code == COMMAND_CHOICE) {
            pixels += 8;
        } else if (code >= 0x100) {
            Port_RtlText_AddWidth(code, fixed, &pixels, &rest);
        }
    }
    return pixels + Port_RtlText_WidthRest(rest);
}

/* How much to narrow the line that starts with `code`, so that it fits. Lines
 * are broken for a name of usual width, and a player can choose a wider one. */
static float FitLine(const Token* token, u32 code, u32 width, bool fixed) {
    u32 rest = 0, pixels = 0;

    Port_RtlText_AddWidth(code, fixed, &pixels, &rest);
    pixels += Port_RtlText_WidthRest(rest) + RestWidth(token, fixed);
    return pixels > width + 1 ? (float)width / pixels : 1; /* both parts were rounded up */
}

static void PlotMirrored(const WStruct* canvas, u32 code, s32 x, s32 left);
static void PlotGlyph(const WStruct* canvas, u32 code, s32 x, s32 rowOffset, s32 left);
static void PlotMarks(const Token* token, const WStruct* canvas, u32 code, s32 x, s32 left);

/* Port_RtlText_Draw for a line with outlines. */
static u32 DrawSmoothRtl(Token* token, WStruct* canvas, u32 code, u32 left, u32 width) {
    const s32 units = Port_RtlOutline_Units();
    const bool fixed = canvas->unk1 != 0;
    const CharacterKind kind = Classify(code);
    PortTextLine* line = OpenLine(canvas, left, left + width);
    const u8* shape;
    s32 advance, pen, x, natural, offset = 0, origin;
    u32 moved;
    float stretch = 1;

    if (line == NULL) {
        return 0;
    }
    if (line->canvasPen == 0xffff) {
        const s32 start = (s32)(left + left + width - canvas->unk6) * units;
        const s32 over =
            start + Overhang(code, Advance(code, fixed)) - (s32)(line->firstColumn + line->columns) * 8 * units;
        line->inset = over > 0 ? over : 0;
        line->fit = FitLine(token, code, left + width - canvas->unk6 - RoundUp(line->inset), fixed);
    }
    advance = Advance(code, fixed) * line->fit;
    pen = SyncPen(line, canvas);
    /* the advances of a narrowed line are rounded, so allow for less than a pixel */
    if (token->rtlInRun && pen - line->runStart >= line->runWidth - (line->fit < 1 ? units - 1 : 0)) {
        token->rtlInRun = 0;
    }
    if (!token->rtlInRun && (kind == KIND_DIGIT || kind == KIND_LATIN)) {
        line->runStart = pen;
        line->runWidth = RunWidth(token, code, fixed, Advance) * line->fit;
        token->rtlInRun = 1;
    }
    x = (s32)(left + left + width) * units - pen;
    if (token->rtlInRun) {
        x += 2 * (pen - line->runStart) - line->runWidth;
    } else {
        x -= advance;
    }
    x -= line->inset;
    origin = line->firstColumn * 8 * units;
    if (x > (s32)left * units - units) { /* the canvas pen rounds up, so allow for a fraction */
        if (FindOutline(code, false, &natural, &shape)) {
            if (fixed && natural != advance) {
                stretch = FitCell(Sized(code, natural), Advance(code, fixed), &offset);
            }
            stretch *= line->fit;
            offset *= line->fit;
            x += offset - (IsRimmed(code) ? RIM_PIXELS * units : 0);
            AddShape(line, canvas, code, x - origin, Baseline(code), stretch);
            if (Port_RtlText_IsShaped(code)) {
                AddMarks(token, line, canvas, code, x - origin, line->fit);
            }
        } else {
            const u16 oldPen = canvas->unk6;
            /* The width of outlined text allows for the rim on both sides. An icon after it stays clear of the rim. */
            const s32 rim = token->unk05 == 1 && line->count != 0 ? 2 * RIM_PIXELS : 0;
            const s32 nearest = FloorDivide(x + units / 2, units);
            const s32 pixel = nearest - rim;
            u8* tiles = BeginArt(line, canvas);
            if (code >> 8 == BANK_MIRRORED_ICON) {
                PlotMirrored(canvas, BANK_ICON << 8 | (code & 0xff), pixel, left);
            } else if (Port_RtlText_IsShaped(code)) {
                PlotGlyph(canvas, code, nearest - (IsRimmed(code) ? RIM_PIXELS : 0), 0, left);
                PlotMarks(token, canvas, code, nearest - (IsRimmed(code) ? RIM_PIXELS : 0), left);
            } else if (pixel >= 0) {
                canvas->unk6 = pixel;
                sub_0805F7DC(code, canvas);
            }
            EndArt(canvas, tiles);
            canvas->unk6 = oldPen;
        }
    }
    moved = MovePen(line, canvas, code, pen + advance);
    Port_TextLayer_Label(line, canvas->unk8, line->firstColumn);
    return moved;
}

bool Port_RtlText_DrawFitted(const char* text, u32 length, WStruct* canvas) {
    const u16 width = canvas->unk4;
    const u8 fixed = canvas->unk1;
    char copy[32];
    PortTextLine* line;
    Token token;
    u32 code, natural, i;
    int first;
    bool rtl;

    if (!Port_TextLayer_IsOn() || length >= sizeof(copy)) {
        return false;
    }
    memcpy(copy, text, length);
    copy[length] = '\0';
    InitToken(&token, (uintptr_t)copy);
    rtl = Port_RtlText_LineIsRtl(&token);
    {
        Token measured = token;
        natural = GetFontStrWith(&measured, 0) & 0xffff;
    }
    canvas->unk1 = 0;
    canvas->unk4 = natural > width ? natural : width;
    while ((code = Port_RtlText_GetCharacter(&token)) > 1) {
        if (rtl) {
            Port_RtlText_Draw(&token, canvas, code, 0, canvas->unk4);
        } else {
            sub_0805F7DC(code, canvas);
        }
    }
    canvas->unk4 = width;
    canvas->unk1 = fixed;
    line = Port_TextLayer_Find(canvas->unk8, 0, &first);
    if (line != NULL && natural > width) {
        for (i = 0; i < line->count; i++) {
            line->shapes[i].x *= (float)width / natural;
            line->shapes[i].scaleX *= (float)width / natural;
            Port_TextLayer_Bounds(&line->shapes[i]);
        }
    }
    return true;
}

/* ---- drawing ---- */

/* `rowOffset` moves a mark to its place; letters are drawn at 0. */
static void PlotGlyph(const WStruct* canvas, u32 code, s32 x, s32 rowOffset, s32 left) {
    const bool outlined = code >> 8 == BANK_RTL_OUTLINED;
    const u32 glyph = code & 0xff;
    const u8* colors = Port_Text_GetColorTable(canvas);
    const u8* cell;
    s32 column, columns, row;

    if (glyph >= sFont.glyphCount) {
        return;
    }
    cell = sFont.cells[outlined] + glyph * CELL_BYTES;
    columns = sFont.widths[outlined][glyph];
    if (outlined) { /* one column of outline on either side */
        columns += 2;
        x--;
    }
    for (column = 0; column < columns; column++, x++) {
        u8* dest;
        if (x < left || x >= canvas->unk4) {
            continue;
        }
        dest = (u8*)canvas->unk8 + (x >> 3) * 0x40 + ((x & 7) >> 1);
        for (row = 0; row < CELL_ROWS; row++) {
            const u8 pair = cell[row * CELL_ROW_BYTES + column / 2];
            const u32 pixel = column & 1 ? pair >> 4 : pair & 0xf;
            const s32 y = row + rowOffset;
            u8* out = dest + y * 4;
            /* The line starts out as paper, and a mark can reach over the next letter. */
            if (pixel == 0 || y < 0 || y >= CELL_ROWS) {
                continue;
            }
            /* An outline never covers a neighbour. */
            if (outlined && pixel == 1 && (x & 1 ? *out >> 4 : *out & 0xf) != 0) {
                continue;
            }
            *out = x & 1 ? (*out & 0x0f) | colors[0x10 + pixel] : (*out & 0xf0) | colors[pixel];
        }
    }
}

typedef struct {
    const u8* anchor;
    s32 letterWidth;
    s32 x[2]; /* above, below: the last mark drawn there */
    s32 row[2];
    bool used[2];
} MarkPlace;

static void PlotMark(const WStruct* canvas, u32 bank, u32 number, MarkPlace* place, s32 letterX, s32 left) {
    const u8* extra = &sFont.extras[(number - 1) * 4];
    const bool outlined = bank == BANK_RTL_OUTLINED;
    const u32 side = extra[1] == EXTRA_MARK_BELOW;
    const s32 height = extra[2];
    const s32 width = sFont.widths[outlined][extra[0]];
    s32 x, row; /* the mark's left column in the letter and its top row */

    if (!place->used[side]) {
        x = (place->anchor[side * 2] - width + 1) >> 1;
        if (x > place->letterWidth - width) { /* never over the letter before this one */
            x = place->letterWidth - width;
        }
        row = side ? place->anchor[3] : place->anchor[1] - height + 1;
    } else {
        row = side ? place->row[side] + height + 1 : place->row[side] - height - 1;
        x = place->x[side];
        if (row < 0 || row + height > CELL_ROWS) { /* no room to stack them */
            row = place->row[side];
            x -= width + 1;
        }
    }
    if (row < 0) {
        row = 0;
    } else if (row + height > CELL_ROWS) {
        row = CELL_ROWS - height;
    }
    place->used[side] = true;
    place->x[side] = x;
    place->row[side] = row;
    PlotGlyph(canvas, bank << 8 | extra[0], letterX + x, row - outlined, left);
}

/* The marks that belong to `code`, which was just read from `token`. */
static void PlotMarks(const Token* token, const WStruct* canvas, u32 code, s32 x, s32 left) {
    const u32 bank = code >> 8;
    const u32 outlined = bank == BANK_RTL_OUTLINED;
    const u32 glyph = code & 0xff;
    MarkPlace place = { 0 };
    Token ahead;
    u32 number, i;

    if (sFont.extraCount == 0) {
        return;
    }
    place.anchor = &sFont.anchors[outlined][glyph * 4];
    place.letterWidth = sFont.widths[outlined][glyph];
    if (token->rtlMark0 != 0) {
        PlotMark(canvas, bank, token->rtlMark0, &place, x, left);
    }
    if (token->rtlMark1 != 0) {
        PlotMark(canvas, bank, token->rtlMark1, &place, x, left);
    }
    /* Marks after a ligature belong to its second letter. */
    for (i = 0; i < sFont.ligatureCount * 2u; i++) {
        if (sFont.ligatures[i / 2 * 4 + 2] + (i & 1) == glyph) {
            place.anchor = &sFont.anchors[outlined][(sFont.glyphCount + i) * 4];
            place.used[0] = place.used[1] = false;
            break;
        }
    }
    ahead = *token;
    for (i = 0; i < MARK_LIMIT && (number = NextMark(&ahead)) != 0; i++) {
        PlotMark(canvas, bank, number, &place, x, left);
    }
}

static void PlotMirrored(const WStruct* canvas, u32 code, s32 x, s32 left) {
    u8 pixels[8 * CELL_ROWS];
    u8* colors = (u8*)Port_Text_GetColorTable(canvas);
    s32 column;

    UnpackTextNibbles(sub_0805F25C(code), pixels);
    for (column = 7; column >= 0; column--, x++) {
        if (x < left || x >= canvas->unk4) {
            continue;
        }
        if (canvas->unk04 == 1) {
            sub_080026F2(&pixels[column], canvas->unk8, colors, x);
        } else {
            sub_080026C4(&pixels[column], canvas->unk8, colors, x);
        }
    }
}

u32 Port_RtlText_DrawShaped(u32 code, WStruct* canvas) {
    const u32 pen = canvas->unk6;
    const u32 end = pen + Port_RtlText_ShapedWidth(code);

    if (code >> 8 == BANK_MIRRORED_ICON) {
        PlotMirrored(canvas, BANK_ICON << 8 | (code & 0xff), pen, 0);
    } else {
        PlotGlyph(canvas, code, pen, 0, 0);
    }
    canvas->unk6 = end < canvas->unk4 ? end : canvas->unk4;
    return canvas->unk6 - pen;
}

u32 Port_RtlText_Draw(Token* token, WStruct* canvas, u32 code, u32 left, u32 width) {
    const bool fixed = canvas->unk1 != 0;
    const u32 pen = canvas->unk6;
    const u32 advance = GlyphWidth(code, fixed);
    const CharacterKind kind = Classify(code);
    u32 newPen;
    s32 x;

    if (Port_TextLayer_IsOn()) {
        return DrawSmoothRtl(token, canvas, code, left, width);
    }
    if (token->rtlInRun && pen - token->rtlRunStart >= token->rtlRunWidth) {
        token->rtlInRun = 0;
    }
    if (!token->rtlInRun && (kind == KIND_DIGIT || kind == KIND_LATIN)) {
        token->rtlRunStart = pen;
        token->rtlRunWidth = RunWidth(token, code, fixed, GlyphWidth);
        token->rtlInRun = 1;
    }
    /* The pen counts from the right edge; inside a run, from the run's left edge. */
    x = (s32)(left + width) - (s32)(pen - left);
    if (token->rtlInRun) {
        x += 2 * (s32)(pen - token->rtlRunStart) - (s32)token->rtlRunWidth;
    } else {
        x -= (s32)advance;
    }
    if (x >= (s32)left) {
        if (code >> 8 == BANK_MIRRORED_ICON) {
            PlotMirrored(canvas, BANK_ICON << 8 | (code & 0xff), x, left);
        } else if (Port_RtlText_IsShaped(code)) {
            PlotGlyph(canvas, code, x, 0, left);
            PlotMarks(token, canvas, code, x, left);
        } else {
            canvas->unk6 = x;
            sub_0805F7DC(code, canvas);
        }
    }
    newPen = pen + advance;
    if (newPen > canvas->unk4) {
        newPen = canvas->unk4;
    }
    canvas->unk6 = newPen;
    return newPen > pen ? newPen - pen : 0;
}

/* The cursor of a line with outlines, at pixel x of the line. Anything but the arrow removes it. */
static bool DrawSmoothCursor(u32 code, WStruct* canvas, s32 x, u32 left) {
    const float units = Port_RtlOutline_Units();
    const u8* arrow;
    s32 advance;
    int first;
    u32 i, kept = 0;
    PortTextLine* line = Port_TextLayer_IsOn() ? Port_TextLayer_Find(canvas->unk8, left >> 3, &first) : NULL;

    if (line == NULL) {
        return false;
    }
    if (!Port_RtlOutline_Find(BANK_MIRRORED_ICON << 8 | (ICON_CHOICE_ARROW & 0xff), &advance, &arrow)) {
        const u16 limit = canvas->unk4;
        u8* tiles;
        line->firstColumn = first;
        tiles = BeginArt(line, canvas);
        canvas->unk4 = (first + line->columns) * 8;
        PlotMirrored(canvas, code, x, left);
        canvas->unk4 = limit;
        EndArt(canvas, tiles);
        return true;
    }
    x -= first * 8;
    for (i = 0; i < line->count; i++) {
        if (line->shapes[i].shape != arrow || line->shapes[i].x != x) {
            line->shapes[kept++] = line->shapes[i];
        }
    }
    line->count = kept;
    if ((code & 0xff) == (ICON_CHOICE_ARROW & 0xff)) {
        Port_TextLayer_Add(line, arrow, x, Port_RtlOutline_Baseline() / units, 1 / units, 1 / units, Ink(canvas, 14),
                           1);
    }
    Port_TextLayer_Label(line, canvas->unk8, first);
    return true;
}

void Port_RtlText_DrawChoiceCursor(u32 code, WStruct* canvas, u32 lineWidth) {
    const u16 pen = canvas->unk6;
    const u16 limit = canvas->unk4;
    const s32 left = pen >= lineWidth ? lineWidth : 0;
    const s32 x = left + (s32)lineWidth - (pen - left) - 8;

    if (!DrawSmoothCursor(code, canvas, x, left)) {
        /* The limit belongs to the last line printed; the choice may be on the other one. */
        canvas->unk4 = left + lineWidth;
        PlotMirrored(canvas, code, x, left);
        canvas->unk4 = limit;
    }
    canvas->unk6 = pen + 8;
}

u16 Port_RtlText_MirrorKeys(u16 keys) {
    u16 mirrored = keys & ~(DPAD_LEFT | DPAD_RIGHT);
    if (keys & DPAD_LEFT) {
        mirrored |= DPAD_RIGHT;
    }
    if (keys & DPAD_RIGHT) {
        mirrored |= DPAD_LEFT;
    }
    return mirrored;
}

/* ---- speech ---- */

static size_t EncodeUtf8(char* utf8, u32 codepoint) {
    if (codepoint == 0) {
        return 0;
    }
    if (codepoint < 0x80) {
        utf8[0] = (char)codepoint;
        return 1;
    }
    if (codepoint < 0x800) {
        utf8[0] = (char)(0xc0 | codepoint >> 6);
        utf8[1] = (char)(0x80 | (codepoint & 0x3f));
        return 2;
    }
    utf8[0] = (char)(0xe0 | codepoint >> 12);
    utf8[1] = (char)(0x80 | (codepoint >> 6 & 0x3f));
    utf8[2] = (char)(0x80 | (codepoint & 0x3f));
    return 3;
}

static size_t EncodeMark(char* utf8, u32 number) {
    return number != 0 ? EncodeUtf8(utf8, Read16(&sFont.codepoints[sFont.extras[(number - 1) * 4] * 4])) : 0;
}

bool Port_RtlText_AppendUtf8(const Token* token, char* text, size_t capacity, size_t* length, u32 code) {
    char utf8[3 * (2 + 2 + MARK_LIMIT)];
    size_t size;
    const u32 glyph = code & 0xff;
    const u8* codepoints;
    Token ahead = *token;
    u32 number, i;

    if (code >> 8 == BANK_MIRRORED_ICON || glyph >= sFont.glyphCount) {
        return true;
    }
    codepoints = &sFont.codepoints[glyph * 4];
    size = EncodeUtf8(utf8, Read16(codepoints));
    size += EncodeMark(utf8 + size, token->rtlMark0);
    size += EncodeMark(utf8 + size, token->rtlMark1);
    size += EncodeUtf8(utf8 + size, Read16(codepoints + 2));
    for (i = 0; i < MARK_LIMIT && (number = NextMark(&ahead)) != 0; i++) {
        size += EncodeMark(utf8 + size, number);
    }
    if (*length >= capacity || size >= capacity - *length) {
        return false;
    }
    memcpy(text + *length, utf8, size);
    *length += size;
    text[*length] = '\0';
    return true;
}
