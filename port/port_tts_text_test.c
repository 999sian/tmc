#include "port_tts_text.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition)                                                                                              \
    do {                                                                                                              \
        if (!(condition)) {                                                                                           \
            fprintf(stderr, "Line %d: %s failed\n", __LINE__, #condition);                                              \
            return EXIT_FAILURE;                                                                                      \
        }                                                                                                             \
    } while (0)

int main(void) {
    /* French, German, Spanish, Italian and western punctuation. Include
     * a newline command, a different font bank, and an unmapped byte. */
    const uint32_t tokens[] = {
        0x144, 0x1E9, 0x16A, 0x1E0, 0x120, 0x19C, 0x1E7, 0x19F, 0x120,
        0x1DC, 0x1DF, 0x120, 0x1A1, 0x1F1, 0x1BF, 0x120, 0x1EC, 0x1F9, 0x120,
        0x192, 0x1A3, 0x15C, 1, 0x4E9, 0x180, 0x17F, 0,
    };
    const char expected[] =
        "D\xC3\xA9j\xC3\xA0 \xC5\x93\xC3\xA7\xC5\xB8 \xC3\x9C\xC3\x9F "
        "\xC2\xA1\xC3\xB1\xC2\xBF \xC3\xAC\xC3\xB9 \xE2\x80\x99\xE2\x99\xAA'";
    char text[64] = "";
    size_t length = 0;
    for (size_t i = 0; i < sizeof(tokens) / sizeof(*tokens); i++)
        CHECK(Port_TTS_AppendTextGlyph(text, sizeof(text), &length, tokens[i], true));
    CHECK(length == sizeof(expected) - 1);
    CHECK(strcmp(text, expected) == 0);

    char bounded[6] = { 'A', '\0', 'x', 'x', 'x', '!' };
    length = 1;
    CHECK(!Port_TTS_AppendTextGlyph(bounded, 3, &length, 0x1E9, true));
    CHECK(length == 1 && memcmp(bounded, "A\0xxx!", sizeof(bounded)) == 0);
    CHECK(!Port_TTS_AppendTextGlyph(bounded, 4, &length, 0x1A3, true));
    CHECK(length == 1 && memcmp(bounded, "A\0xxx!", sizeof(bounded)) == 0);
    CHECK(Port_TTS_AppendTextGlyph(bounded, 5, &length, 0x1A3, true));
    CHECK(length == 4 && memcmp(bounded, "A\xE2\x99\xAA\0!", sizeof(bounded)) == 0);
    CHECK(!Port_TTS_AppendTextGlyph(bounded, 5, &length, 0x141, true));
    CHECK(length == 4 && bounded[4] == '\0' && bounded[5] == '!');

    text[0] = '\0';
    length = 0;
    CHECK(Port_TTS_AppendTextGlyph(text, sizeof(text), &length, 0x1E9, false));
    CHECK(length == 0 && text[0] == '\0');
    CHECK(Port_TTS_AppendTextGlyph(text, sizeof(text), &length, 0x141, false));
    CHECK(strcmp(text, "A") == 0);
    puts("TTS glyph encoding tests passed");
    return EXIT_SUCCESS;
}
