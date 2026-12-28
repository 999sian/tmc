#include "port_rtl_name.h"
#include "affine.h"
#include "common.h"
#include "fileselect.h"
#include "main.h"
#include "menu.h"
#include "message.h"
#include "port_gba_mem.h"
#include "port_rom.h"
#include "port_rtl_text.h"
#include "port_text_layer.h"
#include "screen.h"
#include "sound.h"
#include "subtask.h"
#include <string.h>

extern void sub_08051574(u32 sfx); /* src/fileselect.c: sound, copy gSave to its slot, redraw the names */
extern u32 sub_0805F76C(uintptr_t textIdOrPtr, WStruct* canvas);

/* File format, see docs/RTL-TEXT.md. */
enum {
    MARKER_SIZE = 16,
    HEADER_SIZE = 16,
    PAGE_HEADER_SIZE = 8,
    ROWS = 5,
    PAGES_MIN = 2,
    PAGES_MAX = 3,
    PAGE_RTL = 1,
};
static const u8 sMarkerMagic[8] = { 'P', 'I', 'C', 'O', 'K', 'E', 'Y', 1 };
static const u8 sKeysMagic[8] = { 'R', 'T', 'L', 'K', 'E', 'Y', 'S', 1 };

/* The screen, as the original lays it out. */
enum {
    GRID_LEFT = 20,
    GRID_WIDTH = 13 * 16,
    CANVAS_LEFT = 8, /* the keys' background tiles start here; the first column stays empty */
    CANVAS_CELLS = 28,
    CANVAS_WIDTH = CANVAS_CELLS * 8,
    CELL_BYTES = 0x40, /* two tiles, one over the other */
    FIRST_TILE = 2,    /* tiles 0 and 1 stay empty */
    KEY_PALETTE = 15,
    LETTER_WIDTH = 8, /* of the original font on these screens */
    SPACE_WIDTH = 10,
    INK = 14,

    BUTTON_ROW = ROWS,
    FRAME_BUTTON_FIRST = 12, /* pictures of the bottom row */
    FRAME_BUTTON_LAST = 17,
    FRAME_NONE = 0xff,

    SLOT_NAME_X = 17, /* the name on the slot's sprite */
    SLOT_NAME_Y = -9,
    SLOT_NAME_CELLS = 6,
    SLOT_SPARE_CELLS = 2, /* loaded with the name but not on the sprite */
    SLOT_CELLS = SLOT_NAME_CELLS + SLOT_SPARE_CELLS,
    SLOT_NAME_WIDTH = SLOT_NAME_CELLS * 8,
    SLOT_BYTES = SLOT_CELLS * CELL_BYTES,
    SLOT_VRAM = 0x06014000,
    SLOT_TILE = 0x200,
    ENTRY_NAME_X = 25, /* the name while it is being typed */

    SFX_CONFIRM = 0x6a,
    SFX_ERASE = 0x6c,
};

/* Same fields as the original screen. */
#define KEY_COLUMN gGenericMenu.unk10.a[0]
#define KEY_ROW gGenericMenu.unk10.a[1]
#define BUTTON gGenericMenu.unk10.a[2]
#define NAME_LENGTH gGenericMenu.unk10.a[3]
#define PAGE gMenu.column_idx

typedef struct {
    bool rtl;
    u8 columns;
    u8 pitch;
    u8 tabFrame;
    u8 eraseFrame;
    const u8* keys; /* columns * ROWS codes in screen order, 0 is no key */
} KeyPage;

static struct {
    const u8* marker;
    bool active;
    u8 pageCount;
    u8 endFrame;
    KeyPage pages[PAGES_MAX];
} sKeys;

/* The slot's name is wider than the room on its sprite. */
static bool sSlotIsWide[NUM_SAVE_SLOTS];

static s32 Distance(s32 a, s32 b) {
    return a > b ? a - b : b - a;
}

static u32 Read32(const u8* p) {
    return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24;
}

/* ---- keys ---- */

static bool FrameIsValid(u32 frame) {
    return frame >= FRAME_BUTTON_FIRST && frame <= FRAME_BUTTON_LAST;
}

static bool LoadPage(KeyPage* page, const u8* data, u32 size, u32* used) {
    u32 i, keys = 0;

    if (size < PAGE_HEADER_SIZE) {
        return false;
    }
    page->rtl = (data[0] & PAGE_RTL) != 0;
    page->columns = data[1];
    page->pitch = data[2];
    page->tabFrame = data[3];
    page->eraseFrame = data[4];
    page->keys = data + PAGE_HEADER_SIZE;
    *used = PAGE_HEADER_SIZE + page->columns * ROWS;
    if (page->columns == 0 || page->pitch < LETTER_WIDTH || page->columns * page->pitch > GRID_WIDTH || *used > size ||
        !FrameIsValid(page->tabFrame) || !FrameIsValid(page->eraseFrame)) {
        return false;
    }
    for (i = 0; i < page->columns * (u32)ROWS; i++) {
        const u32 code = page->keys[i];
        /* Codes below a space are commands. */
        if (code != 0 && (code < ' ' || (code >= 0x80 && !Port_RtlText_IsScriptCode(code)))) {
            return false;
        }
        keys += code != 0;
    }
    return keys != 0;
}

/* The marker sits right before the font's, so it belongs to the same table. */
static bool LoadKeys(const u8* fontMarker) {
    const u8* marker = fontMarker - MARKER_SIZE;
    const u8* data;
    u32 offset, size, used, i;

    if (fontMarker < gRomData + MARKER_SIZE || memcmp(marker, sMarkerMagic, sizeof(sMarkerMagic)) != 0) {
        return false;
    }
    offset = Read32(marker + 8) - 0x08000000u;
    size = Read32(marker + 12);
    if (offset >= gRomSize || size > gRomSize - offset || size < HEADER_SIZE) {
        return false;
    }
    data = gRomData + offset;
    if (memcmp(data, sKeysMagic, sizeof(sKeysMagic)) != 0) {
        return false;
    }
    sKeys.pageCount = data[8];
    sKeys.endFrame = data[9];
    if (sKeys.pageCount < PAGES_MIN || sKeys.pageCount > PAGES_MAX || !FrameIsValid(sKeys.endFrame)) {
        return false;
    }
    data += HEADER_SIZE;
    size -= HEADER_SIZE;
    for (i = 0; i < sKeys.pageCount; i++) {
        if (!LoadPage(&sKeys.pages[i], data, size, &used)) {
            return false;
        }
        data += used;
        size -= used;
    }
    return true;
}

void Port_RtlName_Reset(void) {
    memset(&sKeys, 0, sizeof(sKeys));
    memset(sSlotIsWide, 0, sizeof(sSlotIsWide));
}

bool Port_RtlName_HasKeys(void) {
    const u8* marker = Port_RtlText_GetMarker();

    if (marker == NULL) {
        return false;
    }
    if (marker != sKeys.marker) {
        sKeys.active = LoadKeys(marker);
        sKeys.marker = marker;
    }
    return sKeys.active;
}

/* The menu's fields are shared with other screens, so never trust the page. */
static const KeyPage* CurrentPage(void) {
    return &sKeys.pages[PAGE < sKeys.pageCount ? PAGE : 0];
}

static u32 KeyAt(const KeyPage* page, u32 row, u32 column) {
    return row < ROWS && column < page->columns ? page->keys[row * page->columns + column] : 0;
}

static s32 KeyCentre(const KeyPage* page, u32 column) {
    return GRID_LEFT + (GRID_WIDTH - page->columns * page->pitch) / 2 + page->pitch / 2 + column * page->pitch;
}

/* The key of `row` nearest to `x`, or -1 if the row is empty. */
static s32 NearestKey(const KeyPage* page, u32 row, s32 x) {
    s32 best = -1, bestDistance = 0;
    u32 column;

    for (column = 0; column < page->columns; column++) {
        const s32 distance = Distance(KeyCentre(page, column), x);
        if (KeyAt(page, row, column) != 0 && (best < 0 || distance < bestDistance)) {
            best = column;
            bestDistance = distance;
        }
    }
    return best;
}

/* ---- bottom row: the pages, erase, end ---- */

static u32 ButtonCount(void) {
    return sKeys.pageCount + 2;
}

static s32 ButtonX(u32 index) {
    /* The original positions for four and for five buttons. */
    static const u8 x[][5] = { { 0x2e, 0x62, 0x96, 0xca, 0 }, { 0x2c, 0x54, 0x7c, 0xa4, 0xcc } };
    return x[sKeys.pageCount - PAGES_MIN][index];
}

static u32 NearestButton(s32 x) {
    u32 i, best = 0;

    for (i = 1; i < ButtonCount(); i++) {
        if (Distance(ButtonX(i), x) < Distance(ButtonX(best), x)) {
            best = i;
        }
    }
    return best;
}

bool Port_RtlName_GetButton(u32 index, s32* x, u32* frame) {
    if (!Port_RtlName_HasKeys()) {
        return false;
    }
    if (index >= ButtonCount()) {
        *x = 0xfff;
        *frame = FRAME_NONE;
        return true;
    }
    *x = ButtonX(index);
    if (index < sKeys.pageCount) {
        *frame = sKeys.pages[index].tabFrame;
    } else {
        *frame = index == sKeys.pageCount ? CurrentPage()->eraseFrame : sKeys.endFrame;
    }
    return true;
}

/* ---- names ---- */

/* A name with a command in it (a damaged save) is left to the original code. */
static bool HasScriptLetter(const u8* name, u32 length) {
    bool found = false;
    u32 i;

    if (!Port_RtlName_HasKeys()) {
        return false;
    }
    for (i = 0; i < length && name[i] != 0; i++) {
        if (name[i] < ' ') {
            return false;
        }
        found |= Port_RtlText_IsScriptCode(name[i]);
    }
    return found;
}

static void BuildText(u8* text, const u8* name, u32 length) {
    u32 i;

    if (HasScriptLetter(name, length)) {
        *text++ = Port_RtlText_GetLineMark();
    }
    for (i = 0; i < length && name[i] != 0; i++) {
        *text++ = name[i];
    }
    *text = 0;
}

const u8* Port_RtlName_GetText(const u8* name) {
    static u8 text[FILENAME_LENGTH + 2];

    if (!HasScriptLetter(name, FILENAME_LENGTH)) {
        return name;
    }
    BuildText(text, name, FILENAME_LENGTH);
    return text;
}

static u32 MeasureText(const u8* text) {
    Token token;

    InitToken(&token, (uintptr_t)text);
    return GetFontStrWith(&token, 0);
}

/* Outlined text sits as high as in a dialogue box; the middle of the slot is a little lower. */
static void CentreOutlines(const u8* canvas, u32 x) {
    int first, i;
    float room = 1.25f;
    PortTextLine* line = Port_TextLayer_Find(canvas, x / 8, &first);

    if (line == NULL) {
        return;
    }
    for (i = 0; i < line->count; i++) { /* the dots of a last yeh reach the lower edge already */
        const float below = TEXT_LINE_HEIGHT - line->shapes[i].bottom;
        room = below < 0 ? 0 : below < room ? below : room;
    }
    Port_TextLayer_Shift(line, room);
}

bool Port_RtlName_DrawSlot(WStruct* canvas, u32 slot, const u8* name) {
    enum { WIDTH = SLOT_BYTES / CELL_BYTES * 8 + 8 }; /* the extra column is where too long a name is cut */
    const u16 limit = canvas->unk4;
    const u8 fixedWidth = canvas->unk1;
    const u8* text;
    u8* cells = canvas->unk8;
    u32 width;

    sSlotIsWide[slot] = false;
    if (!HasScriptLetter(name, FILENAME_LENGTH)) {
        return false;
    }
    text = Port_RtlName_GetText(name);
    width = MeasureText(text);
    if (width > WIDTH) {
        width = WIDTH;
    }
    if (width > SLOT_NAME_WIDTH && Port_TextLayer_IsOn()) {
        width = SLOT_NAME_WIDTH; /* outlined letters are narrowed to fit */
    }
    sSlotIsWide[slot] = width > SLOT_NAME_WIDTH;

    /* Right end at the right end of the sprite's room for a name. */
    MemClear(cells, WIDTH / 8 * CELL_BYTES);
    canvas->unk1 = 0;
    canvas->unk4 = WIDTH;
    canvas->unk6 = WIDTH - width;
    sub_0805F76C((uintptr_t)text, canvas);
    CentreOutlines(cells, WIDTH - width);
    canvas->unk1 = fixedWidth;
    canvas->unk4 = limit;

    cells += CELL_BYTES;
    port_MemCopyToGBA(cells + SLOT_SPARE_CELLS * CELL_BYTES, SLOT_VRAM + slot * SLOT_BYTES,
                      SLOT_NAME_CELLS * CELL_BYTES);
    port_MemCopyToGBA(cells, SLOT_VRAM + slot * SLOT_BYTES + SLOT_NAME_CELLS * CELL_BYTES,
                      SLOT_SPARE_CELLS * CELL_BYTES);
    return true;
}

void Port_RtlName_PlaceSlot(u32 slot, s32 x, s32 y, u32 attributes) {
    enum { SPARE_TILE = SLOT_TILE + SLOT_NAME_CELLS * 2, SHAPE_8X16 = 0x80 };
    /* count, then x, y, shape and tile of each piece */
    /* clang-format off */
    static const u8 pieces[] = {
        SLOT_SPARE_CELLS,
        SLOT_NAME_X - 16, (u8)SLOT_NAME_Y, SHAPE_8X16, SPARE_TILE & 0xff, SPARE_TILE >> 8,
        SLOT_NAME_X - 8, (u8)SLOT_NAME_Y, SHAPE_8X16, (SPARE_TILE + 2) & 0xff, (SPARE_TILE + 2) >> 8,
    };
    /* clang-format on */

    if (slot < NUM_SAVE_SLOTS && sSlotIsWide[slot]) {
        gOamCmd.x = x;
        gOamCmd.y = y;
        gOamCmd._4 = 0;
        gOamCmd._6 = 0;
        gOamCmd._8 = attributes + slot * SLOT_CELLS * 2;
        sub_080ADA04(&gOamCmd, (void*)pieces);
    }
}

/* ---- drawing the keys ---- */

/* An open box: a blank key would look like no key. */
static void PlotSpace(const WStruct* canvas, u32 left) {
    enum { TOP = 10, BOTTOM = 12 };
    const u8* colors = Port_Text_GetColorTable(canvas);
    u32 x, y;

    for (y = TOP; y <= BOTTOM; y++) {
        for (x = left; x < left + SPACE_WIDTH; x++) {
            u8* out = (u8*)canvas->unk8 + (x >> 3) * CELL_BYTES + y * 4 + ((x & 7) >> 1);
            if (y == BOTTOM || x == left || x == left + SPACE_WIDTH - 1) {
                *out = x & 1 ? (*out & 0x0f) | colors[0x10 + INK] : (*out & 0xf0) | colors[INK];
            }
        }
    }
}

static void KeyText(u8* text, u32 code) {
    const u8 name[] = { code, 0 };
    BuildText(text, name, 1);
}

static void DrawKey(WStruct* canvas, u32 code, s32 centre) {
    if (Port_RtlText_IsScriptCode(code)) {
        u8 text[3];
        KeyText(text, code);
        canvas->unk1 = 0;
        canvas->unk6 = centre - (s32)MeasureText(text) / 2;
        sub_0805F76C((uintptr_t)text, canvas);
    } else if (code > ' ') {
        canvas->unk1 = 1;
        canvas->unk6 = centre - LETTER_WIDTH / 2;
        sub_0805F7DC(code, canvas);
    }
}

static void DrawPage(void) {
    const KeyPage* page = CurrentPage();
    WStruct* canvas = sub_0805F2C8();
    u32 row, column;

    if (canvas == NULL) {
        return;
    }
    canvas->charColor = 0;
    canvas->bgColor = 5;
    canvas->unk4 = CANVAS_WIDTH;
    canvas->unk8 = gTextGfxBuffer;
    MemClear(&gBG1Buffer[4 * 32], 0x400);
    for (row = 0; row < ROWS; row++) {
        const u32 firstTile = FIRST_TILE + row * CANVAS_CELLS * 2;
        u16* map = &gBG1Buffer[(6 + row * 2) * 32 + CANVAS_LEFT / 8];

        MemClear(gTextGfxBuffer, CANVAS_CELLS * CELL_BYTES);
        for (column = 0; column < page->columns; column++) {
            if (KeyAt(page, row, column) == ' ') {
                PlotSpace(canvas, KeyCentre(page, column) - CANVAS_LEFT - SPACE_WIDTH / 2);
            }
        }
        /* The whole row is one line of text, written from left to right. It
         * starts with a space at the edge, so that it owns all of the row's
         * tiles: keys next to each other share some. */
        canvas->unk1 = 1;
        canvas->unk6 = 0;
        sub_0805F7DC(' ', canvas);
        for (column = 0; column < page->columns; column++) {
            DrawKey(canvas, KeyAt(page, row, column), KeyCentre(page, column) - CANVAS_LEFT);
        }
        port_MemCopyToGBA(gTextGfxBuffer, (uintptr_t)BG_VRAM + firstTile * 0x20, CANVAS_CELLS * CELL_BYTES);
        for (column = 0; column < CANVAS_CELLS; column++) {
            map[column] = KEY_PALETTE << 12 | (firstTile + column * 2);
            map[column + 32] = map[column] + 1;
        }
    }
    sub_0805F300(canvas);
    gScreen.bg1.updated = 1;
}

/* ---- input ---- */

static void OpenPage(u32 index) {
    const s32 x = KeyCentre(CurrentPage(), KEY_COLUMN);
    const KeyPage* page;

    if (index >= sKeys.pageCount || index == PAGE) {
        return;
    }
    PAGE = index;
    page = CurrentPage();
    if (KEY_ROW == BUTTON_ROW) {
        KEY_COLUMN = NearestKey(page, 0, x) >= 0 ? NearestKey(page, 0, x) : 0;
    } else {
        while (NearestKey(page, KEY_ROW, x) < 0) {
            KEY_ROW = (KEY_ROW + 1) % ROWS;
        }
        KEY_COLUMN = NearestKey(page, KEY_ROW, x);
    }
    DrawPage();
    SoundReq(SFX_TEXTBOX_SWAP);
}

static void MoveVertically(s32 step) {
    const KeyPage* page = CurrentPage();
    const s32 x = KeyCentre(page, KEY_COLUMN);

    do {
        KEY_ROW = (KEY_ROW + step + ROWS + 1) % (ROWS + 1);
    } while (KEY_ROW != BUTTON_ROW && NearestKey(page, KEY_ROW, x) < 0);
    if (KEY_ROW == BUTTON_ROW) {
        BUTTON = NearestButton(x);
    } else {
        KEY_COLUMN = NearestKey(page, KEY_ROW, x);
    }
}

static void MoveHorizontally(s32 step) {
    const KeyPage* page = CurrentPage();

    if (KEY_ROW == BUTTON_ROW) {
        s32 x;
        u32 column, best = 0;
        BUTTON = (BUTTON + step + ButtonCount()) % ButtonCount();
        x = ButtonX(BUTTON);
        for (column = 1; column < page->columns; column++) {
            if (Distance(KeyCentre(page, column), x) < Distance(KeyCentre(page, best), x)) {
                best = column;
            }
        }
        KEY_COLUMN = best;
    } else {
        do {
            KEY_COLUMN = (KEY_COLUMN + step + page->columns) % page->columns;
        } while (KeyAt(page, KEY_ROW, KEY_COLUMN) == 0);
    }
}

static void MoveToEnd(void) {
    const u32 end = ButtonCount() - 1;

    if (KEY_ROW != BUTTON_ROW || BUTTON != end) {
        KEY_ROW = BUTTON_ROW;
        BUTTON = end - 1;
        MoveHorizontally(1);
        SoundReq(SFX_TEXTBOX_NEXT);
    }
}

/* As in the original, a letter typed after the last place replaces the last one. */
static void TypeKey(void) {
    const u32 code = KeyAt(CurrentPage(), KEY_ROW, KEY_COLUMN);
    const u32 index = NAME_LENGTH < FILENAME_LENGTH ? NAME_LENGTH : FILENAME_LENGTH - 1;

    if (code != 0) {
        gSave.name[index] = code;
        NAME_LENGTH = index + 1;
        sub_08051574(SFX_6B);
    }
}

static void EraseLetter(void) {
    if (NAME_LENGTH != 0) {
        NAME_LENGTH--;
        gSave.name[NAME_LENGTH] = 0;
        sub_08051574(SFX_ERASE);
    }
}

static void FinishName(void) {
    s32 i;

    for (i = FILENAME_LENGTH - 1; i >= 0 && (gSave.name[i] == 0 || gSave.name[i] == ' '); i--) {
        gSave.name[i] = 0;
    }
    sub_08051574(SFX_CONFIRM);
    SetMenuType(gSave.name[0] != 0 ? 2 : 3); /* save the new file, or leave */
}

static void PressButton(void) {
    if (BUTTON < sKeys.pageCount) {
        OpenPage(BUTTON);
    } else if (BUTTON == sKeys.pageCount) {
        EraseLetter();
    } else {
        FinishName();
    }
}

void Port_RtlName_Open(void) {
    const KeyPage* page;

    if (!Port_RtlName_HasKeys()) {
        return;
    }
    PAGE = 0;
    page = CurrentPage();
    KEY_COLUMN = page->rtl ? page->columns - 1 : 0;
    KEY_ROW = BUTTON_ROW;
    MoveVertically(1);
    DrawPage();
}

void Port_RtlName_HandleInput(void) {
    switch (gInput.newKeys) {
        case A_BUTTON:
            if (KEY_ROW == BUTTON_ROW) {
                PressButton();
            } else {
                TypeKey();
            }
            return;
        case B_BUTTON:
            if (NAME_LENGTH != 0) {
                EraseLetter();
            } else {
                MoveToEnd();
            }
            return;
        case START_BUTTON:
            if (KEY_ROW == BUTTON_ROW && BUTTON == ButtonCount() - 1) {
                FinishName();
            } else {
                MoveToEnd();
            }
            return;
        case L_BUTTON:
            OpenPage(PAGE - 1);
            return;
        case R_BUTTON:
            OpenPage(PAGE + 1);
            return;
    }
    switch (gInput.menuScrollKeys) {
        case DPAD_UP:
            MoveVertically(-1);
            break;
        case DPAD_DOWN:
            MoveVertically(1);
            break;
        case DPAD_LEFT:
            MoveHorizontally(-1);
            break;
        case DPAD_RIGHT:
            MoveHorizontally(1);
            break;
        default:
            return;
    }
    SoundReq(SFX_TEXTBOX_NEXT);
}

s32 Port_RtlName_KeyCursorX(void) {
    return KeyCentre(CurrentPage(), KEY_COLUMN);
}

s32 Port_RtlName_PenX(void) {
    /* A full name keeps the arrow over its last letter. */
    const u32 length = NAME_LENGTH < FILENAME_LENGTH ? NAME_LENGTH : FILENAME_LENGTH - 1;
    u8 text[FILENAME_LENGTH + 2];
    u32 width = 0;

    if (length != 0 ? !HasScriptLetter(gSave.name, length) : !CurrentPage()->rtl) {
        return ENTRY_NAME_X + 2 + length * LETTER_WIDTH;
    }
    if (length != 0) {
        BuildText(text, gSave.name, length);
        width = MeasureText(text);
        if (width > SLOT_NAME_WIDTH && Port_TextLayer_IsOn()) {
            width = SLOT_NAME_WIDTH;
        }
    }
    return ENTRY_NAME_X + SLOT_NAME_WIDTH - LETTER_WIDTH / 2 - (s32)width;
}
