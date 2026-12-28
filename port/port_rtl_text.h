#ifndef PORT_RTL_TEXT_H
#define PORT_RTL_TEXT_H

/* Right-to-left game text: contextual letter forms, ligatures and
 * right-anchored placement for strings stored in logical order.
 *
 * Off unless the string table of the current language is preceded by a marker
 * (docs/RTL-TEXT.md). Retail ROMs and existing translations have no marker, so
 * every entry point below returns before touching anything. */

#include "global.h"
#include "message.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Forget the cached marker lookup. Call after (re)loading the ROM tables. */
void Port_RtlText_Reset(void);

/* True when the current language's string table carries a valid marker. */
bool Port_RtlText_IsActive(void);

/* The active table's 16-byte marker, or NULL. Other data that belongs to the
 * table can put its own marker right before it. */
const u8* Port_RtlText_GetMarker(void);
/* True for the bytes that stand for the patch's letters, symbols and marks. */
bool Port_RtlText_IsScriptCode(u32 byte);
u8 Port_RtlText_GetLineMark(void);

/* GetCharacter with shaping. Only valid while active. */
u32 Port_RtlText_GetCharacter(Token* token);

/* True when the next line of `token` runs right to left: its first letter decides. Does not advance it. */
bool Port_RtlText_LineIsRtl(const Token* token);
/* True when any line of the string does. */
bool Port_RtlText_StringIsRtl(u32 textIndex);
/* True when the line with the choice arrow is, for answers that sit side by side. */
bool Port_RtlText_ChoiceIsRtl(u32 textIndex);

/* Codes in these banks only ever come out of Port_RtlText_GetCharacter. */
#define PORT_RTL_BANK_FIRST 9
static inline bool Port_RtlText_IsShaped(u32 code) {
    return (code >> 8) >= PORT_RTL_BANK_FIRST;
}
u32 Port_RtlText_ShapedWidth(u32 code);

/* Text with outlines (port_text_layer.h). Both return false when there are none,
 * and the caller goes on with the 12-pixel font. */

/* Add a character's width to a line's: whole pixels, and a rest that
 * Port_RtlText_WidthRest turns into pixels at the end of the line. */
#define PORT_RTL_WIDTH_RIM 0x8000
bool Port_RtlText_AddWidth(u32 code, bool fixed, u32* pixels, u32* rest);
u32 Port_RtlText_WidthRest(u32 rest);
/* sub_0805F7DC. `moved` receives how far the pen moved. */
bool Port_RtlText_DrawSmooth(u32 code, WStruct* canvas, u32* moved);
/* Narrows the left-to-right line drawn next, `width` pixels wide, to `room` pixels. 0, 0 ends it. */
void Port_RtlText_FitLatin(u32 width, u32 room);
/* One line of up to `length` characters, with the font's own spacing and
 * narrowed if it is wider than the canvas. For names, whose cells have a fixed
 * width in the 12-pixel font. */
bool Port_RtlText_DrawFitted(const char* text, u32 length, WStruct* canvas);

/* Draw `code`, just read from `token`, on a right-to-left line that occupies
 * [left, left + width) of the canvas. Returns how far the pen moved. */
u32 Port_RtlText_Draw(Token* token, WStruct* canvas, u32 code, u32 left, u32 width);

/* The rest of sub_0805F7DC for a shaped `code`: its 12-pixel glyph at the pen. */
u32 Port_RtlText_DrawShaped(u32 code, WStruct* canvas);

/* Mirrored counterpart of sub_0805F8E4 (choice arrow) for a `lineWidth` px row. */
void Port_RtlText_DrawChoiceCursor(u32 code, WStruct* canvas, u32 lineWidth);

/* Swap left and right, for choices that are laid out right to left. */
u16 Port_RtlText_MirrorKeys(u16 keys);

/* Append the letters behind `code`, just read from `token`, as UTF-8 (text to
 * speech). Same contract as Port_TTS_AppendTextGlyph. */
bool Port_RtlText_AppendUtf8(const Token* token, char* text, size_t capacity, size_t* length, u32 code);

/* ---- provided by src/text.c ---- */
void InitToken(Token* token, uintptr_t textIndexOrPtr);
u32 GetCharacterRaw(Token* token);
u32 GetFontStrWith(Token* token, u32 allLines);
u32* sub_0805F25C(u32 code);
u32 sub_0805F7DC(u32 code, WStruct* canvas);
const u8* Port_Text_GetColorTable(const WStruct* canvas);

#ifdef __cplusplus
}
#endif

#endif /* PORT_RTL_TEXT_H */
