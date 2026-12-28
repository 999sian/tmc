# Right-to-Left Text

Project Picori can draw game text from right to left, with letters that change shape and join. It is meant for translations into Arabic, Persian, Urdu, Hebrew and similar scripts.

The feature is data driven. A translation patch switches it on by placing a small marker in front of its string table. Retail ROMs and patches without the marker are drawn exactly as before. No such translation ships with this project.

## What a patch provides

1. A string table, repointed in the usual way.
2. A font block with the letters of the script.
3. A 16-byte marker that ends exactly where the string table starts.

The patch must stay data only. The ARM code in the ROM is not executed.

All numbers are little endian. Addresses are GBA addresses (`0x08000000` and up).

### Marker

| Offset | Size | Meaning |
|---|---|---|
| 0 | 8 | `PICORTL` and the version byte `01` |
| 8 | 4 | Address of the font block |
| 12 | 4 | Size of the font block |

The marker is looked up for the string table of the current language, so one ROM can hold right-to-left and left-to-right languages side by side. If the marker or the font block does not make sense, the feature stays off.

### Font block

| Offset | Size | Meaning |
|---|---|---|
| 0 | 8 | `RTLFONT` and the version byte `01` |
| 8 | 1 | First letter code (`0x80` or higher) |
| 9 | 1 | Number of letters |
| 10 | 1 | Number of symbols |
| 11 | 1 | Line mark, a code outside the ranges below |
| 12 | 2 | Number of glyphs, at most 256 |
| 14 | 1 | Number of ligatures |
| 15 | 1 | Number of extras, at most 15 |
| 16 | 4 | Reserved, 0 |

Then, without gaps:

| Table | Entry |
|---|---|
| Letters | first glyph, join (0 never joins, 1 joins the letter before it, 2 joins on both sides) |
| Symbols | glyph |
| Ligatures | first letter code, second letter code, glyph, 0 |
| Extras | glyph, kind (0 stroke, 1 mark above, 2 mark below), height of the mark in pixels, 0 |
| Characters | two 16-bit Unicode values per glyph for text to speech, 0 for none |
| Widths, normal | 1 byte per glyph, at most 24 |
| Widths, outlined | 1 byte per glyph, at most 22 |
| Glyphs, normal | 192 bytes per glyph |
| Glyphs, outlined | 192 bytes per glyph |
| Anchors, normal | only if there are extras, see below |
| Anchors, outlined | the same |

Letter codes start at the first letter code. Symbol codes follow the letters, and extra codes follow the symbols.

A letter's glyphs are stored in the order isolated, joined to the previous letter, joined to the next, joined to both. Letters with join 0 have the first one only and letters with join 1 the first two. A ligature has two: isolated and joined to the previous letter.

Each glyph is 24x16 pixels at 4 bits per pixel, 12 bytes per row, low nibble first. Pixel 0 is paper and 14 is the ink, as in the original font. The outlined set is for headings. There the glyph starts at column 1, pixel 1 is the outline, and the outline takes one column on either side of the width.

### Strokes and marks

A stroke (kind 0) is a flat glyph that joins on both sides, such as the Arabic tatweel. The letter before it takes its joined shape whatever comes next.

A mark takes no width and is drawn over or under the letter written before it. Joining and ligatures look through marks. A mark's ink starts in the top row of its cell, or one row lower in the outlined set.

The anchor tables say where marks go. They have one entry per glyph, then two per ligature for marks written after its second letter:

| Byte | Meaning |
|---|---|
| 0 | Centre of a mark above, in half pixels from the left side of the glyph |
| 1 | Bottom row of a mark above |
| 2 | Centre of a mark below, in half pixels |
| 3 | Top row of a mark below |

## Writing strings

- Store text in reading order. Do not shape or reverse it.
- Start a line with the line mark if its first character is not a letter of the script. A line that contains a letter of the script becomes right-to-left from that point on, so it is simplest to start every line with the mark. Icons, digits and spaces that the game itself puts in front of a string, as in area names, do not change its direction.
- Numbers and Latin words, such as the player's name, keep their own direction inside the line. Brackets are mirrored.
- Colour changes do not break a word.
- Break lines yourself. The limits are the same as in the original (208 pixels in dialogue).
- Lines that the game centres stay centred. Other lines start at the right side of their box.
- Choices run from right to left, and the left and right keys follow them.

## Tests

`python3 tools/rtl_text_regression_test.py` runs the text code on a made-up font. It needs no ROM.
