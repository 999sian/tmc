#include "port_rtl_text.h"
#include "enemy.h" /* sub_080026C4 / sub_080026F2 */
#include "main.h"
#include "port_rom.h"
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
    return FontIsValid();
}

void Port_RtlText_Reset(void) {
    memset(&sFont, 0, sizeof(sFont));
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
        sFont.active = LoadFont(table);
        sFont.table = table;
        sFont.known = true;
    }
    return sFont.active;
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

static u32 ShapeLetter(Token* token, u32 byte) {
    const u32 join = LetterJoin(byte);
    const u32 joinedToPrevious = join != JOIN_NONE && token->rtlJoin;
    u32 glyph, next, mark, i;
    u32 marks[2] = { 0, 0 };
    const u8* ligature;
    Token ahead = *token;

    /* A mark on the first letter does not break a ligature. */
    next = RtlByte(GetCharacterRaw(&ahead));
    for (i = 0; i < MARK_LIMIT && (mark = MarkNumber(next)) != 0; i++) {
        if (i < ARRAY_COUNT(marks)) {
            marks[i] = mark;
        }
        next = RtlByte(GetCharacterRaw(&ahead));
    }
    ligature = next != 0 ? FindLigature(byte, next) : NULL;
    if (ligature != NULL) {
        *token = ahead;
        token->rtlMark0 = marks[0];
        token->rtlMark1 = marks[1];
        token->rtlJoin = LetterJoin(next) == JOIN_BOTH;
        return ligature[2] + joinedToPrevious;
    }

    glyph = sFont.letters[(byte - sFont.firstLetter) * 2] + joinedToPrevious;
    if (join == JOIN_BOTH) {
        u32 code;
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
            return code;
        }
        if (code < 0x100) {
            if (code == COMMAND_CHOICE) {
                token->rtlJoin = 0;
            }
            return code;
        }
        byte = RtlByte(code);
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

static u32 GlyphWidth(u32 code, bool fixed) {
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
static u32 RunWidth(const Token* token, u32 code, bool fixed) {
    Token ahead = *token;
    CharacterKind kind = Classify(code);
    bool latin = kind == KIND_LATIN;
    bool separator = false;
    u32 width = GlyphWidth(code, fixed);
    u32 pendingWidth = 0, pending = 0, i;

    for (i = 0; i < SCAN_LIMIT; i++) {
        code = Port_RtlText_GetCharacter(&ahead);
        if (IsSilentCommand(code)) {
            continue;
        }
        if (code < 0x100 || Port_RtlText_IsShaped(code)) {
            break;
        }
        kind = Classify(code);
        pendingWidth += GlyphWidth(code, fixed);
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
    for (i = 0; i < MARK_LIMIT && (number = MarkNumber(RtlByte(GetCharacterRaw(&ahead)))) != 0; i++) {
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

u32 Port_RtlText_Draw(Token* token, WStruct* canvas, u32 code, u32 left, u32 width) {
    const bool fixed = canvas->unk1 != 0;
    const u32 pen = canvas->unk6;
    const u32 advance = GlyphWidth(code, fixed);
    const CharacterKind kind = Classify(code);
    u32 newPen;
    s32 x;

    if (token->rtlInRun && pen - token->rtlRunStart >= token->rtlRunWidth) {
        token->rtlInRun = 0;
    }
    if (!token->rtlInRun && (kind == KIND_DIGIT || kind == KIND_LATIN)) {
        token->rtlRunStart = pen;
        token->rtlRunWidth = RunWidth(token, code, fixed);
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

void Port_RtlText_DrawChoiceCursor(u32 code, WStruct* canvas, u32 lineWidth) {
    const u16 pen = canvas->unk6;
    const u16 limit = canvas->unk4;
    const s32 left = pen >= lineWidth ? lineWidth : 0;

    /* The limit belongs to the last line printed; the choice may be on the other one. */
    canvas->unk4 = left + lineWidth;
    PlotMirrored(canvas, code, left + (s32)lineWidth - (pen - left) - 8, left);
    canvas->unk4 = limit;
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
    for (i = 0; i < MARK_LIMIT && (number = MarkNumber(RtlByte(GetCharacterRaw(&ahead)))) != 0; i++) {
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
