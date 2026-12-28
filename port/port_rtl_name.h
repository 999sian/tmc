#ifndef PORT_RTL_NAME_H
#define PORT_RTL_NAME_H

/* Player names in a right-to-left script: the keys of the name entry screen,
 * and the name on the file slots.
 *
 * The keys come from the translation (docs/RTL-TEXT.md, "Name entry keys").
 * Without them the original screen runs unchanged. */

#include "global.h"
#include "save.h"
#include "structures.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Forget the cached keys. Call after (re)loading the ROM tables. */
void Port_RtlName_Reset(void);

/* True when the current language brings its own keys. */
bool Port_RtlName_HasKeys(void);

/* ---- name entry, replaces the pages in src/fileselect.c ---- */

/* First page, cursor on its first key. */
void Port_RtlName_Open(void);
/* One frame of input. Call only if there are keys. */
void Port_RtlName_HandleInput(void);

/* Screen x of the key cursor and of the arrow over the next letter. */
s32 Port_RtlName_KeyCursorX(void);
s32 Port_RtlName_PenX(void);
/* Button `index` of the bottom row: its x and its frame. False without keys. */
bool Port_RtlName_GetButton(u32 index, s32* x, u32* frame);

/* ---- names ---- */

/* Only a translation with keys has such names; everything else is left to the
 * original code. */

/* `name` as a string for the text code. If it has a letter of the script, that
 * is a copy that starts with the line mark, valid until the next call. */
const u8* Port_RtlName_GetText(const u8* name);

/* Draw the name of file slot `slot`. False if it has no letter of the script;
 * the original code draws it then. */
bool Port_RtlName_DrawSlot(WStruct* canvas, u32 slot, const u8* name);
/* The slot's sprite is at (x, y). Adds the part of a long name that the
 * sprite has no room for. `attributes` are its palette and priority. */
void Port_RtlName_PlaceSlot(u32 slot, s32 x, s32 y, u32 attributes);

#ifdef __cplusplus
}
#endif

#endif /* PORT_RTL_NAME_H */
