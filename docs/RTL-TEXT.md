# Right-to-Left Text

Project Picori can draw game text from right to left, with letters that change shape and join. It is meant for translations into Arabic, Persian, Urdu, Hebrew and similar scripts.

The feature is data driven. A translation patch switches it on by placing a small marker in front of its string table. Retail ROMs and patches without the marker are drawn exactly as before. No such translation ships with this project.

## What a patch provides

1. A string table, repointed in the usual way.
2. A font block with the letters of the script.
3. A 16-byte marker that ends exactly where the string table starts.

It can also bring keys for the name entry screen, see below.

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
| 16 | 4 | Offset of the outlines from the start of the block, 0 for none |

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

### Outlines (optional)

With this section the port draws text as smooth shapes at window resolution instead of 12-pixel glyphs. There is no setting for it. The shapes come from the patch, as triangle meshes made ahead of time, so the port does not have to parse a font file.

Everything that the game's text code draws is covered: dialogue, story screens, names, menus, signs and the file screen, with Latin letters and digits in them. Lines are laid out with the font's own widths. The letters are drawn after the picture filter, and they follow the original text in position, colour, fades, windows and sprites in front of it. A line that is too long for its box, for instance because of a long player name, is narrowed until it fits.

The pixel glyphs are still needed. They are used when the section is missing or damaged, and in places that only know pixels, such as save states and bug report pictures. Characters without an outline keep their pixels.

The section lies inside the font block, after the tables above.

| Offset | Size | Meaning |
|---|---|---|
| 0 | 8 | `RTLOUTL` and the version byte `01` |
| 8 | 2 | Units per game pixel |
| 10 | 2 | Units from the top of a line down to the baseline |
| 12 | 2 | Number of entries |
| 14 | 2 | Offset of the picture table in the section, divided by 16, or 0 |
| 16 | 8 each | Entries, sorted by code: code (16 bits), advance (signed 16 bits), offset of the shape in the section (32 bits, 0 for a space) |

The entries are followed by one record per glyph and two per ligature, in the same order as the anchor tables. Each has four signed 16-bit numbers: x and y of a mark above, then x and y of a mark below, in units from the left end of the letter and up from the baseline.

Codes are what the text code uses inside:

| Code | Character |
|---|---|
| `0x900` + n | Glyph n of this font block |
| `0x100` + c | Latin letters, digits and punctuation |
| `0x300` + n | Symbols that strings write as `0F nn`, such as arrows |
| `0xB01` | The choice cursor on a right-to-left line |
| `0x600` + n, `0x700` + n | Button pictures |
| any of these + `0x4000` | The rim behind the same character in headings: the shape made about one pixel wider |

A shape is:

| Size | Meaning |
|---|---|
| 2 | Number of contours |
| 2 | Number of points |
| 2 | Number of triangles |
| 2 | 0 |
| 2 per contour | Points in the contour, at least 3 |
| 4 per point | x and y, signed, y up |
| 6 per triangle | Three point numbers |

Outer contours run counter-clockwise and holes clockwise. Let joining strokes reach about a third of a pixel into the next letter, otherwise a thin gap can show.

A damaged outline section is ignored and the pixel font is used.

### Pictures (optional)

Some words are pictures and not text, such as menu banners and HUD actions. A patch replaces their tiles with its own. If it also describes them here, the port recognises those tiles in sprite memory and draws the word as shapes.

The picture table starts at a multiple of 16 in the outline section. All offsets are from the start of that section.

| Size | Meaning |
|---|---|
| 4 | Number of pictures, at most 256 |
| 4 each | Offset of a picture record |

A record has a header of 8 bytes: number of tiles (16 bits), number of shapes (16 bits) and four zero bytes. The tiles follow:

| Offset | Size | Meaning |
|---|---|---|
| 0 | 2 | x of the tile in the picture, in pixels |
| 2 | 2 | y |
| 4 | 2 | Tile number, counted from the picture's first tile |
| 6 | 2 | 0 |
| 8 | 4 | Offset of the tile in the ROM, 32 bytes, not compressed |
| 12 | 4 | Offset of the same tile without the word, or 0 for an empty one |

Then the shapes, which are drawn in the order of their layers:

| Offset | Size | Meaning |
|---|---|---|
| 0 | 4 | Offset of the shape. Its origin is the picture's top left corner, y up. |
| 4 | 4 | Offset of 64 colours, one byte for each pixel row, or 0 for a single colour |
| 8 | 1 | Colour in the sprite's palette, 0 to 15 |
| 9 | 1 | Layer, 0 to 3 |
| 10 | 2 | x to add to the shape, in pixels |

A picture is only replaced while all of its tiles are in sprite memory exactly as in the ROM. It can have up to 6 colours in one pixel row and up to 24 different combinations of colour, colour table and layer. One with more keeps its pixels.

## Writing strings

- Store text in reading order. Do not shape or reverse it.
- Start a line with the line mark if its first character is not a letter of the script. A line that contains a letter of the script becomes right-to-left from that point on, so it is simplest to start every line with the mark. Icons, digits and spaces that the game itself puts in front of a string, as in area names, do not change its direction.
- Numbers and Latin words, such as the player's name, keep their own direction inside the line. Brackets are mirrored.
- Colour changes do not break a word. A ligature or mark has the colour of its first letter.
- Break lines yourself. The limits are the same as in the original (208 pixels in dialogue).
- Lines that the game centres stay centred. Other lines start at the right side of their box.
- Choices run from right to left, and the left and right keys follow them.

## Name entry keys

A patch can bring its own keys for the name entry screen, so that players write their name in the script of the translation. Without them the original screen is used and names are drawn as before.

The keys have a second 16-byte marker, directly in front of the `PICORTL` one:

| Offset | Size | Meaning |
|---|---|---|
| 0 | 8 | `PICOKEY` and the version byte `01` |
| 8 | 4 | Address of the key block |
| 12 | 4 | Size of the key block |

The key block starts with a header of 16 bytes:

| Offset | Size | Meaning |
|---|---|---|
| 0 | 8 | `RTLKEYS` and the version byte `01` |
| 8 | 1 | Number of pages, 2 or 3 |
| 9 | 1 | Picture of the end button |
| 10 | 6 | Reserved, 0 |

The pages follow without gaps:

| Offset | Size | Meaning |
|---|---|---|
| 0 | 1 | 1 if the page is right-to-left, otherwise 0 |
| 1 | 1 | Number of columns |
| 2 | 1 | Distance between columns in pixels, at least 8. All columns together take at most 208. |
| 3 | 1 | Picture of the page's tab |
| 4 | 1 | Picture of the erase button while this page is open |
| 5 | 3 | Reserved, 0 |
| 8 | 5 x columns | One code per key in screen order: left to right, then top to bottom. 0 leaves a gap. |

A key is a letter, symbol or mark of the script, or an ASCII character. The space is drawn as an open box. The pictures are frames 12 to 17 of sprite 325: the four tabs of the original (12 and 13 are only used by the Japanese game), erase and end. A patch can redraw them.

The first page is open at first, with the cursor on its first key: at the right end if the page is right-to-left. The L and R buttons go to the tab on the left and on the right.

A name is still 6 bytes in the save file, in reading order. A name with a letter of the script is a right-to-left line: it starts at the right side of the file slot, and other letters and numbers in it keep their own direction. Any other name looks as it always did. Accented Latin letters share their codes with the script, so names that use them change their look while such a patch is active.

## Tests

`python3 tools/rtl_text_regression_test.py` runs the text code on a made-up font, and `python3 tools/rtl_name_regression_test.py` the name entry keys on a made-up keyboard. They need no ROM. It also covers the outlines and pictures, up to the finished frame.
