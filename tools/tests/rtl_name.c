/* Runs port/port_rtl_name.c with the made-up script of rtl_text.c and a made-up keyboard. */
#define main RtlTextMain
#include "rtl_text.c"
#undef main
#include "affine.h"
#include "common.h"
#include "fileselect.h"
#include "menu.h"
#include "port_rtl_name.h"
#include "screen.h"
#include "sound.h"

enum {
    KEYS = 0xc000,
    KEYS_SIZE = 16 + 2 * 8 + 5 * 3 + 5 * 13,
    RIGHT_END = 20 + 208,
    NAME_X = 25,
    NAME_END = NAME_X + 48
};
enum { ERASE_BUTTON = 2, END_BUTTON };

Input gInput;
Screen gScreen;
OAMCommand gOamCmd;
u8 _gMenuSharedStorage[0x40] __attribute__((aligned(8)));
u8 gTextGfxBuffer[0xd00];
static int sFinished, sPieces, sStored;

void SoundReq(u32 sound) {
    (void)sound;
}
void sub_08051574(u32 sound) {
    (void)sound, sStored++;
}
void SetMenuType(u32 type) {
    sFinished = type;
}
void ram_sub_080ADA04(OAMCommand* command, void* pieces) {
    (void)command, sPieces += *(u8*)pieces;
}
void sub_080ADA04(OAMCommand* command, void* pieces) {
    ram_sub_080ADA04(command, pieces);
}

/* A right-to-left page of three columns with gaps, then a Latin page. */
static void BuildKeys(void) {
    static const u8 script[5][3] = {
        { ALONE, RIGHT, DUAL }, { 0, 0, SYMBOL }, { 0, 0, 0 }, { ' ', 0, 0 }, { '1', '2', '3' }
    };
    u8* p = gRomData + KEYS;

    memset(p, 0, KEYS_SIZE);
    memcpy(p, "RTLKEYS\x01", 8), p[8] = 2, p[9] = 17, p += 16;
    p[0] = 1, p[1] = 3, p[2] = 20, p[3] = 12, p[4] = 13, p += 8;
    memcpy(p, script, 15), p += 15;
    p[1] = 13, p[2] = 16, p[3] = 14, p[4] = 16, p += 8;
    for (int i = 0; i < 65; i++)
        p[i] = i < 26 ? 'A' + i : i < 52 ? 'a' + i - 26 : i < 62 ? '0' + i - 52 : i == 64 ? ' ' : 0;
    memcpy(gRomData + TABLE - 32, "PICOKEY\x01", 8);
    Put32(TABLE - 24, 0x08000000 + KEYS);
    Put32(TABLE - 20, KEYS_SIZE);
    Port_RtlName_Reset();
}

static void Press(u32 key) {
    gInput.newKeys = key;
    gInput.menuScrollKeys = key & (DPAD_UP | DPAD_DOWN | DPAD_LEFT | DPAD_RIGHT);
    Port_RtlName_HandleInput();
}

static void ExpectName(const char* name) {
    char expected[FILENAME_LENGTH + 1] = { 0 };
    strncpy(expected, name, FILENAME_LENGTH);
    assert(memcmp(gSave.name, expected, FILENAME_LENGTH) == 0);
}

static bool CursorIs(int x, int row) {
    return Port_RtlName_KeyCursorX() == x && gGenericMenu.unk10.a[1] == row;
}

static void CheckEntry(void) {
    enum { MIDDLE = 124, LEFT = MIDDLE - 20, RIGHT_KEY = MIDDLE + 20 };
    s32 x;
    u32 frame;

    memset(gSave.name, 0, sizeof(gSave.name));
    Port_RtlName_Open();
    assert(CursorIs(RIGHT_KEY, 0) && Port_RtlName_PenX() == NAME_END - 4);
    Press(DPAD_LEFT), assert(CursorIs(MIDDLE, 0)); /* left is left on screen */
    Press(DPAD_LEFT), Press(DPAD_LEFT), assert(CursorIs(RIGHT_KEY, 0));
    Press(DPAD_RIGHT), assert(CursorIs(LEFT, 0));
    Press(DPAD_DOWN), assert(CursorIs(RIGHT_KEY, 1)); /* the nearest key */
    Press(DPAD_LEFT), assert(CursorIs(RIGHT_KEY, 1));
    Press(DPAD_DOWN), assert(CursorIs(LEFT, 3)); /* row 2 has none */
    Press(DPAD_UP), Press(DPAD_UP), assert(CursorIs(RIGHT_KEY, 0));

    Press(A_BUTTON), Press(DPAD_LEFT), Press(A_BUTTON);
    ExpectName((char[]){ DUAL, RIGHT, 0 });
    assert(sStored == 2 && Port_RtlName_PenX() == NAME_END - 4 - 6); /* the ligature is 6 wide */
    Press(B_BUTTON);
    ExpectName((char[]){ DUAL, 0 });

    assert(Port_RtlName_GetButton(ERASE_BUTTON, &x, &frame) && frame == 13);
    Press(R_BUTTON), Press(R_BUTTON);
    assert(gMenu.column_idx == 1 && Port_RtlName_GetButton(ERASE_BUTTON, &x, &frame) && frame == 16);
    assert(Port_RtlName_GetButton(4, &x, &frame) && x > 240);
    for (int i = 0; i < 8; i++) /* a full name: the last letter is replaced */
        Press(A_BUTTON), Press(DPAD_RIGHT);
    assert((u8)gSave.name[0] == DUAL && gSave.name[1] != 0 && gSave.name[5] != 0 && gGenericMenu.unk10.a[3] == 6);
    for (int i = 0; i < 6; i++)
        Press(B_BUTTON);
    ExpectName("");
    assert(Port_RtlName_PenX() == NAME_X + 2);
    Press(B_BUTTON), assert(gGenericMenu.unk10.a[1] == 5 && gGenericMenu.unk10.a[2] == END_BUTTON);
    Press(START_BUTTON), assert(sFinished == 3); /* no name, no file */
    memcpy(gSave.name, "Ab  ", 5);
    Press(START_BUTTON), assert(sFinished == 2);
    ExpectName("Ab");
    Press(L_BUTTON), Press(L_BUTTON), assert(gMenu.column_idx == 0);
}

static void CheckNames(void) {
    WStruct canvas = { 0 };
    const u8 mixed[FILENAME_LENGTH] = { 'A', 'b', DUAL, '1' }, damaged[FILENAME_LENGTH] = { DUAL, 4, 1 };
    const u8 wide[FILENAME_LENGTH] = { ALONE, ALONE, ALONE, ALONE, ALONE, ALONE };
    const u8* latin = (const u8*)"Farore";

    canvas.unk8 = gTextGfxBuffer;
    canvas.unk1 = 1, canvas.unk4 = 48;
    assert(Port_RtlName_GetText(latin) == latin && !Port_RtlName_DrawSlot(&canvas, 0, latin));
    assert(!Port_RtlName_DrawSlot(&canvas, 0, damaged));
    assert(Port_RtlName_GetText(mixed)[0] == LINE && memcmp(Port_RtlName_GetText(mixed) + 1, mixed, 5) == 0);
    assert(Port_RtlName_DrawSlot(&canvas, 1, mixed) && canvas.unk1 == 1 && canvas.unk4 == 48);
    Port_RtlName_PlaceSlot(1, 0, 0, 0);
    assert(sPieces == 0);
    memset(gRomData + FONT + 20 + 6 + 1 + 4 + 8 + GLYPHS * 4 + G_ALONE, 10, 1); /* a wider letter */
    assert(Port_RtlName_DrawSlot(&canvas, 2, wide));
    Port_RtlName_PlaceSlot(2, 0, 0, 0);
    Port_RtlName_PlaceSlot(3, 0, 0, 0);
    assert(sPieces == 2);
}

static void ExpectOff(void) {
    s32 x;
    u32 frame;
    const u8 name[FILENAME_LENGTH] = { DUAL };
    WStruct canvas = { 0 };

    Port_RtlName_Reset();
    assert(!Port_RtlName_HasKeys() && !Port_RtlName_GetButton(0, &x, &frame));
    assert(Port_RtlName_GetText(name) == name && !Port_RtlName_DrawSlot(&canvas, 0, name));
}

/* Keys that make no sense keep the original screen. */
static void CheckDamagedKeys(void) {
    static const struct {
        u16 offset;
        u8 value;
    } damage[] = { { 7, 2 },  { 8, 1 },   { 8, 3 },  { 8, 4 },     { 9, 11 }, { 9, 18 },    { 17, 0 },    { 17, 11 },
                   { 18, 7 }, { 18, 70 }, { 19, 0 }, { 20, 0xff }, { 24, 4 }, { 24, LINE }, { 24, 0xff }, { 40, 14 } };
    u8* keys = gRomData + KEYS;
    u32 i, round;

    for (i = 0; i < ARRAY_COUNT(damage); i++) {
        const u8 old = keys[damage[i].offset];
        keys[damage[i].offset] = damage[i].value;
        ExpectOff();
        keys[damage[i].offset] = old;
    }
    for (i = 0; i < KEYS_SIZE; i++) {
        Put32(TABLE - 20, i);
        ExpectOff();
    }
    Put32(TABLE - 20, KEYS_SIZE);
    Put32(TABLE - 24, 0x08000000 + ROM_SIZE - KEYS_SIZE + 1);
    ExpectOff();
    Put32(TABLE - 24, 0x08000000 + KEYS);
    srand(1);
    for (round = 0; round < 20000; round++) { /* whatever is accepted has to work */
        BuildKeys();
        for (i = rand() % 4 + 1; i != 0; i--)
            keys[8 + rand() % (KEYS_SIZE - 8)] = rand();
        if (!Port_RtlName_HasKeys())
            continue;
        memset(gSave.name, 0, sizeof(gSave.name));
        memset(&gGenericMenu, 0, sizeof(gGenericMenu));
        Port_RtlName_Open();
        for (i = 0; i < 40; i++) {
            Press(1 << rand() % 10);
            assert(Port_RtlName_KeyCursorX() >= 20 && Port_RtlName_KeyCursorX() <= RIGHT_END);
            assert(gGenericMenu.unk10.a[3] <= FILENAME_LENGTH);
        }
    }
    BuildKeys();
    assert(Port_RtlName_HasKeys());
}

int main(void) {
    Setup();
    Install(TABLE, BuildFont());
    ExpectOff();
    BuildKeys();
    assert(Port_RtlName_HasKeys());
    CheckEntry();
    CheckNames();
    CheckDamagedKeys();
    gSaveHeader->language = 2; /* another language of the same ROM */
    ExpectOff();
    gSaveHeader->language = 1;
    memset(gRomData + TABLE - 16, 0, 8); /* keys without a font */
    Port_RtlText_Reset();
    ExpectOff();
    puts("PASS: name entry keys");
    return 0;
}
