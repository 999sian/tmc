#ifndef PORT_TTS_TEXT_H
#define PORT_TTS_TEXT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Append a GetCharacter token as UTF-8. Use the western glyph table only
 * for western text. Ignore other glyph banks, commands and unmapped bytes.
 * If a glyph will not fit, leave the string and length intact and return
 * false. Capacity includes the terminating NUL. */
bool Port_TTS_AppendTextGlyph(char* text, size_t capacity, size_t* length, uint32_t token, bool western);

#endif
