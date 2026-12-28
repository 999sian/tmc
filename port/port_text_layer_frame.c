/* Where the outlined text is on the screen, and what it looks like there.
 *
 * The answer comes from the PPU itself. The frame is drawn once without the
 * letters, and once more for each colour a pixel row of text uses, with the
 * text's tiles filled with that colour. Pixels that change belong to visible
 * text: not to text behind a sprite, outside a window or on a layer that is
 * off. How they change gives the colour, with every palette, fade and blend
 * applied. Typical dialogue takes three passes. */
#include "port_text_layer.h"
#include "port_hdma.h"
#include "cpu/mode1.h"
#include "virtuappu.h"
#include <stdlib.h>
#include <string.h>

enum {
    TILE_COUNT = MODE1_VRAM_SIZE / TEXT_TILE_SIZE,
    OBJ_TILES = 0x10000 / TEXT_TILE_SIZE,
    SCREEN_WIDTH = MODE1_GBA_WIDTH, /* pitch of the frame buffer */
    SCREEN_HEIGHT = MODE1_GBA_HEIGHT,
    ROW_INKS = 6,    /* colours in one pixel row */
    PLACE_INKS = 16, /* colours in one place */
    PLACE_PAINTS = 24,
    PLACE_LIMIT = 250, /* numbers fit a byte, with 0 for none */
    PLACE_NONE = -1,
    PLACE_CROWDED = -2, /* more colours or paints than a place can have */
    SPAN_LIMIT = 0x6000,
    PATCH_LIMIT = 0x2000,
    SET_LIMIT = 8,
    LAYER_OBJ = 4,
};

/* A tile of video memory that is part of a text. */
typedef struct {
    const PortTextShape* shapes;
    uint16_t count;
    int16_t x, y;        /* in the text */
    const uint8_t* bare; /* without the letters; NULL: a labelled tile */
    bool plain;          /* used in a way outlines cannot follow, so it shows pixels */
} Cell;

/* A text as one layer shows it: position and palette. */
typedef struct {
    const PortTextShape* shapes;
    uint16_t count;
    int16_t x, y; /* screen position of the text's top left corner */
    uint8_t layer, bank, set;
    int16_t left, top, right, bottom; /* the tiles on screen */
    uint8_t rowCount[TEXT_ROWS];
    uint8_t rowInks[TEXT_ROWS][ROW_INKS];
    uint16_t inkMask;
} Place;

/* Part of a tile row on the screen. */
typedef struct {
    int16_t x, y;
    uint16_t tile;
    uint8_t width, place;
} Span;

/* Shapes that are painted alike. */
typedef struct {
    const uint8_t* rowInks;
    uint8_t ink, layer;
} Paint;

typedef struct {
    enum { COLOR_NONE, COLOR_SINGLE, COLOR_VARIES } kind;
    uint32_t color;
} InkColor;

static struct {
    bool active;
    VirtuaPPUMode1GbaMemory real;
    uint8_t vram[MODE1_VRAM_SIZE];
    Cell cells[TILE_COUNT];
    uint16_t cellOf[TILE_COUNT]; /* 1-based, 0: not text */
    uint32_t cellCount;
    uint8_t io[MODE1_GBA_HEIGHT * MODE1_IO_MEM_SIZE];
    uint8_t firstIo[MODE1_IO_MEM_SIZE];
    uint16_t dispcnt[MODE1_GBA_HEIGHT];
    Place places[PLACE_LIMIT];
    uint32_t placeCount;
    Span spans[SPAN_LIMIT];
    uint32_t spanCount;
    bool overflow;
    uint32_t base[SCREEN_WIDTH * SCREEN_HEIGHT];
    uint32_t passes[ROW_INKS][SCREEN_WIDTH * SCREEN_HEIGHT];
    uint8_t owner[SCREEN_WIDTH * SCREEN_HEIGHT]; /* 1-based place whose text shows there */
    PortTextPatch patches[PATCH_LIMIT];
    uint32_t patchCount;
}* sFrame;

/* ---- start and end ---- */

static void BindVram(uint8_t* vram) {
    VirtuaPPUMode1GbaMemory memory = sFrame->real;
    memory.vram = vram;
    virtuappu_mode1_bind_gba_memory(&memory);
}

static uint8_t* TileAt(uint32_t tile) {
    return &sFrame->vram[tile * TEXT_TILE_SIZE];
}

/* The tile without letters. */
static void MakeBare(uint32_t tile) {
    const Cell* cell = &sFrame->cells[sFrame->cellOf[tile] - 1];
    PortTextLabel label;

    if (cell->bare != NULL) {
        memcpy(TileAt(tile), cell->bare, TEXT_TILE_SIZE);
    } else if (Port_TextLayer_ReadLabel(sFrame->real.vram + tile * TEXT_TILE_SIZE, &label)) {
        label.count = 0;
        Port_TextLayer_FlattenLabel(&label, TileAt(tile));
    }
}

/* Show a tile as pixels instead of outlines. */
static void MakePlain(uint32_t tile) {
    Cell* cell = &sFrame->cells[sFrame->cellOf[tile] - 1];
    PortTextLabel label;

    if (cell->plain) {
        return;
    }
    cell->plain = true;
    if (cell->bare != NULL) {
        memcpy(TileAt(tile), sFrame->real.vram + tile * TEXT_TILE_SIZE, TEXT_TILE_SIZE);
    } else if (Port_TextLayer_ReadLabel(sFrame->real.vram + tile * TEXT_TILE_SIZE, &label)) {
        Port_TextLayer_FlattenLabel(&label, TileAt(tile));
    }
}

static void AddPictureCell(int tile, const PortTextPictureTile* picture) {
    Cell* cell = &sFrame->cells[sFrame->cellCount];

    tile += OBJ_TILES;
    if (sFrame->cellOf[tile] == 0) {
        *cell = (Cell){
            .shapes = picture->shapes, .count = picture->count, .x = picture->x, .y = picture->y, .bare = picture->bare
        };
        sFrame->cellOf[tile] = ++sFrame->cellCount;
    }
}

static void FindCells(void) {
    PortTextLabel label;
    uint32_t tile;

    sFrame->cellCount = 0;
    memset(sFrame->cellOf, 0, sizeof(sFrame->cellOf));
    for (tile = 0; tile < TILE_COUNT; tile++) {
        const uint8_t* source = sFrame->real.vram + tile * TEXT_TILE_SIZE;
        Cell* cell = &sFrame->cells[sFrame->cellCount];
        if (!Port_TextLayer_ReadLabel(source, &label)) {
            continue;
        }
        memset(cell, 0, sizeof(*cell));
        cell->x = label.column * 8;
        cell->y = label.row * 8;
        if (label.line != NULL) {
            Port_TextLayer_Touch(label.line);
            cell->shapes = label.line->shapes;
            cell->count = label.count;
        }
        sFrame->cellOf[tile] = ++sFrame->cellCount;
    }
    if (Port_TextLayer_IsOn()) {
        Port_TextPictures_Find(sFrame->real.vram + OBJ_TILES * TEXT_TILE_SIZE, TILE_COUNT - OBJ_TILES, AddPictureCell);
    }
}

bool Port_TextLayer_BeginFrame(void) {
    uint32_t tile;

    Port_TextLayer_NextFrame();
    if (sFrame != NULL) {
        sFrame->patchCount = 0; /* before the check below, which can free the shapes they point to */
    }
    if (!Port_TextLayer_HasLines() && !(Port_TextLayer_IsOn() && Port_TextPictures_Any())) {
        return false;
    }
    if (sFrame == NULL) {
        sFrame = calloc(1, sizeof(*sFrame));
        if (sFrame == NULL) {
            return false;
        }
    }
    Port_TextLayer_EndFrame();
    virtuappu_mode1_get_bound_gba_memory(&sFrame->real);
    FindCells();
    if (sFrame->cellCount == 0) {
        return false;
    }
    memcpy(sFrame->vram, sFrame->real.vram, MODE1_VRAM_SIZE);
    for (tile = 0; tile < TILE_COUNT; tile++) {
        if (sFrame->cellOf[tile] != 0) {
            MakeBare(tile);
        }
    }
    sFrame->active = true;
    BindVram(sFrame->vram);
    return true;
}

void Port_TextLayer_EndFrame(void) {
    if (sFrame != NULL && sFrame->active) {
        sFrame->active = false;
        BindVram(sFrame->real.vram);
    }
}

size_t Port_TextLayer_GetPatches(const PortTextPatch** patches) {
    if (patches != NULL) {
        *patches = sFrame != NULL ? sFrame->patches : NULL;
    }
    return sFrame != NULL ? sFrame->patchCount : 0;
}

/* ---- places on the screen ---- */

static bool AddRowInk(Place* place, int row, uint8_t ink) {
    int i;
    for (i = 0; i < place->rowCount[row]; i++) {
        if (place->rowInks[row][i] == ink) {
            return true;
        }
    }
    if (i == ROW_INKS) {
        return false;
    }
    place->rowInks[row][i] = ink;
    place->rowCount[row]++;
    place->inkMask |= 1u << ink;
    return true;
}

/* The different paints of a place. Returns how many, or -1 if there are too many. */
static int FindPaints(const Place* place, Paint* paints) {
    int count = 0, i, k;
    for (i = 0; i < place->count; i++) {
        const PortTextShape* shape = &place->shapes[i];
        for (k = 0; k < count && (paints[k].ink != shape->ink || paints[k].layer != shape->layer ||
                                  paints[k].rowInks != shape->rowInks);
             k++) {}
        if (k < count) {
            continue;
        }
        if (count == PLACE_PAINTS) {
            return -1;
        }
        paints[count++] = (Paint){ .rowInks = shape->rowInks, .ink = shape->ink, .layer = shape->layer };
    }
    return count;
}

/* Returns false if one row has too many colours. */
static bool FindInks(Place* place) {
    int i, row;
    for (i = 0; i < place->count; i++) {
        const PortTextShape* shape = &place->shapes[i];
        /* one row more on either side for the soft edge */
        for (row = (int)shape->top - 1; row <= (int)shape->bottom + 1; row++) {
            if (row >= 0 && row < TEXT_ROWS &&
                !AddRowInk(place, row, shape->rowInks != NULL ? shape->rowInks[row] : shape->ink)) {
                return false;
            }
        }
    }
    return true;
}

static int FindPlace(const Cell* cell, int x, int y, int layer, int bank) {
    static uint32_t last;
    Paint paints[PLACE_PAINTS];
    Place* place;
    uint32_t i, n;

    for (n = 0; n < sFrame->placeCount; n++) {
        i = (last + n) % sFrame->placeCount;
        place = &sFrame->places[i];
        if (place->shapes == cell->shapes && place->count == cell->count && place->x == x && place->y == y &&
            place->layer == layer && place->bank == bank) {
            last = i;
            return i;
        }
    }
    if (sFrame->placeCount == PLACE_LIMIT) {
        return PLACE_NONE;
    }
    place = &sFrame->places[sFrame->placeCount];
    memset(place, 0, sizeof(*place));
    place->shapes = cell->shapes;
    place->count = cell->count;
    place->x = x;
    place->y = y;
    place->layer = layer;
    place->bank = bank;
    place->left = place->top = INT16_MAX;
    if (!FindInks(place) || FindPaints(place, paints) < 0) {
        return PLACE_CROWDED;
    }
    last = sFrame->placeCount;
    return sFrame->placeCount++;
}

/* `width` pixels at (x, y) show row `tileY` of a tile from its column `tileX` on. */
static void AddSpan(uint32_t tile, int x, int y, int width, int tileX, int tileY, int layer, int bank) {
    const Cell* cell = &sFrame->cells[sFrame->cellOf[tile] - 1];
    Span* span;
    Place* place;
    int index;

    if (cell->count == 0 || cell->plain) {
        return;
    }
    index = FindPlace(cell, x - tileX - cell->x, y - tileY - cell->y, layer, bank);
    if (index == PLACE_CROWDED) {
        MakePlain(tile);
        return;
    }
    if (index == PLACE_NONE || sFrame->spanCount == SPAN_LIMIT) {
        sFrame->overflow = true;
        return;
    }
    place = &sFrame->places[index];
    if (x < place->left)
        place->left = x;
    if (x + width > place->right)
        place->right = x + width;
    if (y < place->top)
        place->top = y;
    if (y >= place->bottom)
        place->bottom = y + 1;
    span = &sFrame->spans[sFrame->spanCount++];
    *span = (Span){ .x = x, .y = y, .tile = tile, .width = width, .place = index };
}

static uint32_t Io16(const uint8_t* io, uint32_t offset) {
    return io[offset] | io[offset + 1] << 8;
}

/* The same steps as virtuappu_mode1_render_text_bg_line, tile by tile. */
static void FindBackgroundSpans(int bg, int line, const uint8_t* io) {
    const uint32_t control = Io16(io, MODE1_IO_BG0CNT + bg * 2);
    const uint32_t charBase = (control >> 2 & 3) * 0x4000;
    const uint32_t screenBase = (control >> 8 & 0x1f) * 0x800;
    const bool wide = control >> 14 & 1, tall = control >> 15 & 1, deep = control >> 7 & 1;
    const uint32_t mosaic = Io16(io, MODE1_IO_MOSAIC);
    const bool blocks = (control >> 6 & 1) && (mosaic & 0xff) != 0;
    const int scrollX = Io16(io, MODE1_IO_BG0HOFS + bg * 4) & 0x1ff;
    const int sourceY = (line + (Io16(io, MODE1_IO_BG0VOFS + bg * 4) & 0x1ff)) & (tall ? 511 : 255);
    const int width = virtuappu_mode1_frame_width();
    const uint16_t* shadow = wide ? NULL : virtuappu_mode1_ws_shadow[bg];
    const bool extended = width > MODE1_GBA_BG_CLIP_X;
    const int shift = virtuappu_mode1_ws_msg_shift;
    const bool box =
        bg == 0 && shift != 0 && extended && line >= virtuappu_mode1_ws_msg_y0 && line < virtuappu_mode1_ws_msg_y1;
    const bool anchored = bg == 0 && virtuappu_mode1_ws_hud_right_anchor != 0 && extended && !box;
    const int boxLeft = virtuappu_mode1_ws_msg_x0, boxRight = virtuappu_mode1_ws_msg_x1;
    const int limit = wide || shadow != NULL || anchored || box ? width : MODE1_GBA_BG_CLIP_X;
    int x, run;

    for (x = 0; x < limit && x < width; x += run) {
        int sample = x, column, pixel, stop = limit < width ? limit : width;
        uint32_t entry, address, tile, tileY;
        bool skip = false;

        if (box) {
            if (x >= boxLeft + shift && x < boxRight + shift) {
                sample = x - shift;
                stop = boxRight + shift;
            } else {
                skip = (x >= boxLeft && x < boxRight) || x >= MODE1_GBA_BG_CLIP_X;
                run = 1;
            }
        } else if (anchored) {
            const int right = width - (MODE1_GBA_BG_CLIP_X - MODE1_WS_HUD_RIGHT_NATIVE_X);
            if (x >= right) {
                sample = x - (width - MODE1_GBA_BG_CLIP_X);
            } else {
                skip = x >= MODE1_WS_HUD_RIGHT_NATIVE_X;
                stop = skip ? right : MODE1_WS_HUD_RIGHT_NATIVE_X;
            }
        }
        if (skip) {
            run = 1;
            continue;
        }
        if (x < MODE1_GBA_BG_CLIP_X && stop > MODE1_GBA_BG_CLIP_X) {
            stop = MODE1_GBA_BG_CLIP_X;
        }
        column = ((sample + scrollX) & (wide ? 511 : 255)) >> 3;
        pixel = (sample + scrollX) & 7;
        run = 8 - pixel;
        if (run > stop - x) {
            run = stop - x;
        }
        if (box && x < boxLeft + shift && x + run > boxLeft + shift) {
            run = boxLeft + shift - x;
        }
        if (box && x < boxLeft && x + run > boxLeft) {
            run = boxLeft - x;
        }
        if (shadow != NULL && x >= MODE1_GBA_BG_CLIP_X) {
            const int index = (column - virtuappu_mode1_ws_shadow_base_tile[bg] + 32) % 32;
            entry = index < MODE1_WS_SHADOW_COLS ? shadow[(sourceY >> 3) % 32 * MODE1_WS_SHADOW_COLS + index] : 0;
        } else {
            const int block = column / 32 + (sourceY >> 8) * (wide ? 2 : 1);
            address = screenBase + block * 0x800 + ((sourceY >> 3) % 32 * 32 + column % 32) * 2;
            entry = address + 1 < MODE1_VRAM_SIZE ? Io16(sFrame->real.vram, address) : 0;
        }
        tileY = sourceY & 7;
        address = charBase + (entry & 0x3ff) * (deep ? 64 : 32) + (deep ? tileY * 8 : 0);
        tile = address / TEXT_TILE_SIZE;
        if (tile >= TILE_COUNT || sFrame->cellOf[tile] == 0) {
            continue;
        }
        if (deep || blocks || (entry & 0xc00) != 0) {
            MakePlain(tile);
        } else {
            AddSpan(tile, x, line, run, pixel, tileY, bg, entry >> 12);
        }
    }
}

/* The same for sprites, after virtuappu_mode1_render_obj_line. */
static void FindSpriteSpans(void) {
    static const uint8_t widths[3][4] = { { 8, 16, 32, 64 }, { 16, 32, 32, 64 }, { 8, 8, 16, 32 } };
    static const uint8_t heights[3][4] = { { 8, 16, 32, 64 }, { 8, 8, 16, 32 }, { 16, 32, 32, 64 } };
    const int frameWidth = virtuappu_mode1_frame_width();
    int i, tx, ty, row;

    for (i = 0; i < MODE1_GBA_OAM_COUNT; i++) {
        const uint16_t* oam = &sFrame->real.oam_mem[i * 4];
        const uint32_t shape = oam[0] >> 14, size = oam[1] >> 14;
        const bool affine = oam[0] >> 8 & 1, deep = oam[0] >> 13 & 1;
        const bool linear = sFrame->dispcnt[0] & MODE1_DISP_OBJ_1D;
        bool plain = affine || deep || (oam[1] & 0x3000) != 0;
        int x = oam[1] & 0x1ff, y = oam[0] & 0xff;

        if ((!affine && (oam[0] >> 9 & 1)) || shape == 3) {
            continue;
        }
        if ((oam[0] >> 12 & 1) && (Io16(sFrame->firstIo, MODE1_IO_MOSAIC) & 0xff00) != 0) {
            plain = true;
        }
        if (y >= SCREEN_HEIGHT) {
            y -= 256;
        }
        if (x >= frameWidth) {
            x -= 512;
        }
        for (ty = 0; ty < heights[shape][size] / 8; ty++) {
            for (tx = 0; tx < widths[shape][size] / 8; tx++) {
                const int step = deep ? 2 : 1;
                const uint32_t tile =
                    OBJ_TILES + (oam[2] & 0x3ff) + (linear ? ty * widths[shape][size] / 8 : ty * 32) * step + tx * step;
                const int left = x + tx * 8 < 0 ? 0 : x + tx * 8;
                const int right = x + tx * 8 + 8 > frameWidth ? frameWidth : x + tx * 8 + 8;
                if (tile >= TILE_COUNT || sFrame->cellOf[tile] == 0) {
                    continue;
                }
                if (plain) {
                    MakePlain(tile);
                    continue;
                }
                for (row = 0; row < 8 && right > left; row++) {
                    const int line = y + ty * 8 + row;
                    if (line >= 0 && line < SCREEN_HEIGHT && (sFrame->dispcnt[line] & MODE1_DISP_OBJ_ON)) {
                        AddSpan(tile, left, line, right - left, left - (x + tx * 8), row, LAYER_OBJ, oam[2] >> 12);
                    }
                }
            }
        }
    }
}

static void FindSpans(void) {
    const bool affine = virtuappu_registers.mode == 2;
    const bool perLine = virtuappu_mode1_pre_line_callback != NULL;
    uint32_t i, kept = 0;
    int line, bg;

    sFrame->placeCount = sFrame->spanCount = 0;
    sFrame->overflow = false;
    for (line = 0; line < SCREEN_HEIGHT; line++) {
        for (bg = 0; bg < (affine ? 2 : 4); bg++) {
            if (sFrame->dispcnt[line] & (MODE1_DISP_BG0_ON << bg)) {
                FindBackgroundSpans(bg, line, &sFrame->io[(perLine ? line : 0) * MODE1_IO_MEM_SIZE]);
            }
        }
    }
    FindSpriteSpans();
    /* leave out tiles that turned out to be used in another way as well */
    for (i = 0; i < sFrame->spanCount; i++) {
        if (!sFrame->cells[sFrame->cellOf[sFrame->spans[i].tile] - 1].plain) {
            sFrame->spans[kept++] = sFrame->spans[i];
        }
    }
    sFrame->spanCount = kept;
}

/* Texts that overlap on the screen are looked at in turn. */
static int MakeSets(void) {
    uint32_t i, k;
    int count = 0;

    for (i = 0; i < sFrame->placeCount; i++) {
        Place* place = &sFrame->places[i];
        for (place->set = 0; place->set < SET_LIMIT - 1; place->set++) {
            for (k = 0; k < i; k++) {
                const Place* other = &sFrame->places[k];
                if (other->set == place->set && other->left < place->right && place->left < other->right &&
                    other->top < place->bottom && place->top < other->bottom) {
                    break;
                }
            }
            if (k == i) {
                break;
            }
        }
        if (place->set >= count) {
            count = place->set + 1;
        }
    }
    return count;
}

/* ---- passes ---- */

static void RenderPass(uint32_t* result) {
    /* HBlank DMA and what it wrote start over, as at the top of the frame. */
    port_hdma_vblank_reset();
    memcpy(sFrame->real.io_mem, sFrame->firstIo, sizeof(sFrame->firstIo));
    virtuappu_render_frame();
    memcpy(result, virtuappu_frame_buffer, sizeof(sFrame->base));
}

static int Distance(uint16_t a, uint16_t b) {
    int total = 0, shift;
    for (shift = 0; shift < 15; shift += 5) {
        total += abs((a >> shift & 31) - (b >> shift & 31));
    }
    return total;
}

/* A colour of the palette that stands out from `ink`, to find text on a background of its own colour. */
static uint8_t ProbeInk(const Place* place, uint8_t ink) {
    const uint16_t* palette =
        (place->layer == LAYER_OBJ ? sFrame->real.obj_palette : sFrame->real.bg_palette) + place->bank * 16;
    int i, best = ink == 1 ? 2 : 1;
    for (i = 1; i < 16; i++) {
        if (Distance(palette[i], palette[ink]) > Distance(palette[best], palette[ink])) {
            best = i;
        }
    }
    return best;
}

/* Fill the set's tiles for a pass. Returns false if no row needs it. */
static bool FillTiles(int set, int pass) {
    bool needed = false;
    uint32_t i;

    for (i = 0; i < sFrame->spanCount; i++) {
        const Span* span = &sFrame->spans[i];
        const Place* place = &sFrame->places[span->place];
        const int row = span->y - place->y;
        const Cell* cell = &sFrame->cells[sFrame->cellOf[span->tile] - 1];
        uint8_t ink;

        if (place->set != set || row < 0 || row >= TEXT_ROWS || place->rowCount[row] == 0) {
            continue;
        }
        if (pass < place->rowCount[row]) {
            ink = place->rowInks[row][pass];
            needed = true;
        } else if (place->rowCount[row] == 1) {
            ink = ProbeInk(place, place->rowInks[row][0]);
            needed |= pass == 1;
        } else {
            ink = place->rowInks[row][0];
        }
        memset(TileAt(span->tile) + (row - cell->y) * 4, ink * 0x11, 4);
    }
    return needed;
}

static void RestoreTiles(int set) {
    uint32_t i;

    for (i = 0; i < sFrame->spanCount; i++) {
        const Span* span = &sFrame->spans[i];
        if (sFrame->places[span->place].set == set && (i == 0 || sFrame->spans[i - 1].tile != span->tile)) {
            MakeBare(span->tile);
        }
    }
}

/* ---- colours ---- */

static uint32_t RowPass(const Place* place, int row, uint8_t ink) {
    uint32_t i;
    for (i = 0; i < place->rowCount[row] && place->rowInks[row][i] != ink; i++) {}
    return i;
}

/* Text that lets the background through changes with it: seen = part * behind + own.
 * Finds `part` and `own`, or gives up if one straight line does not fit all pixels. */
static InkColor SolveInk(const Place* place, uint8_t ink) {
    InkColor result = { COLOR_NONE, 0 };
    double count = 0, sumB[3] = { 0 }, sumS[3] = { 0 }, across = 0, spread = 0, part;
    double own[3];
    const uint8_t number = place - sFrame->places + 1;
    int x, y, c, turn;
    bool same = true;

    for (turn = 0; turn < 3; turn++) {
        for (y = place->top; y < place->bottom; y++) {
            const int row = y - place->y;
            uint32_t pass;
            if (row < 0 || row >= TEXT_ROWS || (pass = RowPass(place, row, ink)) == place->rowCount[row]) {
                continue;
            }
            for (x = place->left; x < place->right; x++) {
                const uint32_t at = y * SCREEN_WIDTH + x;
                const uint32_t seen = sFrame->passes[pass][at], behind = sFrame->base[at];
                if (sFrame->owner[at] != number) {
                    continue;
                }
                if (turn == 0) {
                    same &= count == 0 || seen == result.color;
                    result.color = seen;
                    count++;
                }
                for (c = 0; c < 3; c++) {
                    const double s = seen >> (c * 8) & 0xff, b = behind >> (c * 8) & 0xff;
                    if (turn == 0) {
                        sumS[c] += s;
                        sumB[c] += b;
                    } else if (turn == 1) {
                        across += (b - sumB[c] / count) * (s - sumS[c] / count);
                        spread += (b - sumB[c] / count) * (b - sumB[c] / count);
                    } else {
                        const double error = s - (own[c] + part * b);
                        if (error > 14 || error < -14) {
                            result.kind = COLOR_VARIES;
                            return result;
                        }
                    }
                }
            }
        }
        if (count == 0) {
            return result;
        }
        if (same) {
            result.kind = COLOR_SINGLE;
            return result;
        }
        if (turn == 1) {
            part = spread > 0 ? across / spread : 0;
            if (part < 0 || part > 0.97) {
                result.kind = COLOR_VARIES;
                return result;
            }
            for (c = 0; c < 3; c++) {
                own[c] = (sumS[c] - part * sumB[c]) / count;
            }
        }
    }
    result.kind = COLOR_SINGLE;
    result.color = (uint32_t)((1 - part) * 255 + 0.5) << 24;
    for (c = 0; c < 3; c++) {
        double value = own[c] / (1 - part);
        value = value < 0 ? 0 : value > 255 ? 255 : value;
        result.color |= (uint32_t)(value + 0.5) << (c * 8);
    }
    return result;
}

/* ---- patches ---- */

/* Cover the visible part of a paint with as few rectangles as rows allow. */
static void AddPatches(const Place* place, const Paint* paint, const InkColor* colors) {
    const uint8_t number = place - sFrame->places + 1;
    uint32_t above = sFrame->patchCount, current, i;
    int x, y, start;

    for (y = place->top; y < place->bottom; y++) {
        const int row = y - place->y;
        uint32_t pass;
        uint8_t ink;

        current = sFrame->patchCount;
        if (row < 0 || row >= TEXT_ROWS) {
            continue;
        }
        ink = paint->rowInks != NULL ? paint->rowInks[row] : paint->ink;
        pass = RowPass(place, row, ink);
        if (pass == place->rowCount[row] || colors[ink].kind == COLOR_NONE) {
            above = current;
            continue;
        }
        for (x = place->left; x < place->right; x++) {
            const uint32_t* seen = &sFrame->passes[pass][y * SCREEN_WIDTH];
            const uint8_t* owner = &sFrame->owner[y * SCREEN_WIDTH];
            uint32_t color;

            if (owner[x] != number) {
                continue;
            }
            color = colors[ink].kind == COLOR_VARIES ? seen[x] : colors[ink].color;
            for (start = x; x + 1 < place->right && owner[x + 1] == number &&
                            (colors[ink].kind != COLOR_VARIES || seen[x + 1] == color);
                 x++) {}
            /* carry on with the rectangle above */
            for (i = above; i < current; i++) {
                PortTextPatch* patch = &sFrame->patches[i];
                if (patch->bottom == y && patch->left == start && patch->right == x + 1 && patch->color == color) {
                    patch->bottom++;
                    break;
                }
            }
            if (i < current) {
                continue;
            }
            if (sFrame->patchCount == PATCH_LIMIT) {
                sFrame->overflow = true;
                return;
            }
            sFrame->patches[sFrame->patchCount++] = (PortTextPatch){
                .shapes = place->shapes,
                .rowInks = paint->rowInks,
                .count = place->count,
                .ink = paint->ink,
                .layer = paint->layer,
                .originX = place->x,
                .originY = place->y,
                .left = start,
                .top = y,
                .right = x + 1,
                .bottom = y + 1,
                .color = color,
            };
        }
    }
}

static void AddPlace(const Place* place) {
    InkColor colors[16] = { { COLOR_NONE, 0 } };
    Paint paints[PLACE_PAINTS];
    const int paintCount = FindPaints(place, paints);
    int i, k, layer;

    for (i = 0; i < 16; i++) {
        if (place->inkMask >> i & 1) {
            colors[i] = SolveInk(place, i);
        }
    }
    for (layer = 0; layer < TEXT_LAYERS; layer++) {
        for (k = 0; k < paintCount; k++) {
            if (paints[k].layer == layer) {
                AddPatches(place, &paints[k], colors);
            }
        }
    }
}

/* More than one frame can hold: show all text as pixels. */
static void ShowPixels(void) {
    int tile;
    for (tile = 0; tile < TILE_COUNT; tile++) {
        if (sFrame->cellOf[tile] != 0) {
            MakePlain(tile);
        }
    }
    sFrame->placeCount = sFrame->spanCount = sFrame->patchCount = 0;
}

void Port_TextLayer_Render(void (*correct)(uint32_t* colors, int count)) {
    uint32_t i;
    int set, sets, pass, passCount, x;

    memcpy(sFrame->firstIo, sFrame->real.io_mem, sizeof(sFrame->firstIo));
    virtuappu_mode1_prepare_frame(&virtuappu_registers, sFrame->io, sFrame->dispcnt, NULL, NULL, NULL);
    FindSpans();
    if (sFrame->overflow) {
        ShowPixels();
    }
    sets = MakeSets();
    for (set = 0; set < sets && !sFrame->overflow; set++) {
        if (set == 0) {
            RenderPass(sFrame->base);
        }
        for (passCount = 0; passCount < ROW_INKS && FillTiles(set, passCount); passCount++) {
            RenderPass(sFrame->passes[passCount]);
        }
        RestoreTiles(set);
        memset(sFrame->owner, 0, sizeof(sFrame->owner));
        for (i = 0; i < sFrame->spanCount; i++) {
            const Span* span = &sFrame->spans[i];
            if (sFrame->places[span->place].set != set) {
                continue;
            }
            for (x = span->x; x < span->x + span->width; x++) {
                const uint32_t at = span->y * SCREEN_WIDTH + x;
                for (pass = 0; pass < passCount; pass++) {
                    if (sFrame->passes[pass][at] != sFrame->base[at]) {
                        sFrame->owner[at] = span->place + 1;
                    }
                }
            }
        }
        for (i = 0; i < sFrame->placeCount; i++) {
            if (sFrame->places[i].set == set) {
                AddPlace(&sFrame->places[i]);
            }
        }
    }
    if (sFrame->overflow) { /* the patches did not fit */
        ShowPixels();
        sets = 0;
    }
    if (sets == 0) {
        RenderPass(sFrame->base);
    } else {
        memcpy(virtuappu_frame_buffer, sFrame->base, sizeof(sFrame->base));
    }
    for (i = 0; i < sFrame->patchCount && correct != NULL; i++) {
        uint32_t color = sFrame->patches[i].color | 0xff000000u;
        correct(&color, 1);
        sFrame->patches[i].color = (color & 0xffffff) | (sFrame->patches[i].color & 0xff000000u);
    }
}
