#include "port_text_layer.h"
#include "port_gba_mem.h"
#include "port_rtl_text.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* Lines remembered at a time. Those seen longest ago go first. */
enum { LINE_COUNT = 256 };

/* A label fills a tile, so it is copied or overwritten as a whole. */
typedef struct {
    u32 magic[4];
    u32 serial;
    u8 column;
    u8 row;
    u8 paper;
    u8 columns;
    u16 count;
    u16 zero;
    u32 check;
} Label;
_Static_assert(sizeof(Label) == TEXT_TILE_SIZE, "a label is one tile");

static const u32 sMagic[4] = { 0x9e3779b9, 0x7f4a7c15, 0xf39cc060, 0x5cedc834 };

static PortTextLine* sLines;
static u32 sLastSerial;
static u32 sFrame;
static bool sAvailable;

extern u8 gTextGfxBuffer[0xD00];

void Port_TextLayer_SetAvailable(bool available) {
    sAvailable = available;
    if (!available && sLines != NULL) {
        Port_TextLayer_Flatten(gVram, sizeof(gVram));
        /* An open dialogue goes on in its canvas, with pixels from now on. */
        Port_TextLayer_Flatten(gTextGfxBuffer, sizeof(gTextGfxBuffer));
    }
}

bool Port_TextLayer_IsOn(void) {
    return sAvailable && Port_RtlText_IsActive() && Port_RtlOutline_Units() != 0;
}

void Port_TextLayer_Reset(void) {
    u32 i;
    for (i = 0; sLines != NULL && i < LINE_COUNT; i++) {
        sLines[i].serial = 0;
    }
}

bool Port_TextLayer_HasLines(void) {
    return sLines != NULL;
}

static u32 CheckSum(const Label* label) {
    return (label->serial * 0x01000193u) ^
           (label->column | label->row << 8 | label->paper << 16 | label->columns << 24) ^ (label->count * 0x10001u) ^
           0x5a5a1234u;
}

bool Port_TextLayer_ReadLabel(const void* tile, PortTextLabel* out) {
    Label label;

    if (memcmp(tile, sMagic, sizeof(sMagic)) != 0) {
        return false;
    }
    memcpy(&label, tile, sizeof(label));
    if (label.check != CheckSum(&label) || label.serial == 0 || label.column >= TEXT_LINE_COLUMNS || label.row > 1) {
        return false;
    }
    out->column = label.column;
    out->row = label.row;
    out->count = label.count;
    out->paper = label.paper;
    out->line = sLines != NULL ? &sLines[label.serial % LINE_COUNT] : NULL;
    if (out->line != NULL && (out->line->serial != label.serial || label.column >= out->line->columns)) {
        out->line = NULL;
    }
    return true;
}

PortTextLine* Port_TextLayer_Find(const u8* canvas, int column, int* first) {
    PortTextLabel label;

    if (sLines == NULL || !Port_TextLayer_ReadLabel(canvas + column * 2 * TEXT_TILE_SIZE, &label) || label.row != 0) {
        return NULL;
    }
    *first = column - label.column;
    return label.line;
}

void Port_TextLayer_Label(const PortTextLine* line, u8* canvas, int first) {
    Label label = { { sMagic[0], sMagic[1], sMagic[2], sMagic[3] }, line->serial };
    int i;

    label.paper = line->paper;
    label.columns = line->columns;
    label.count = line->count;
    for (i = 0; i < line->columns * 2; i++) {
        label.column = i / 2;
        label.row = i % 2;
        label.check = CheckSum(&label);
        memcpy(canvas + (first * 2 + i) * TEXT_TILE_SIZE, &label, sizeof(label));
    }
}

/* Serial numbers pick their slot, so skip the ones whose slot was used lately. */
static PortTextLine* Allocate(void) {
    u32 i, serial, best = 0, bestAge = 0;

    if (sLines == NULL) {
        sLines = calloc(LINE_COUNT, sizeof(*sLines));
        if (sLines == NULL) {
            return NULL;
        }
    }
    for (i = 1; i <= LINE_COUNT; i++) {
        const PortTextLine* line;
        serial = sLastSerial + i;
        if (serial == 0) {
            continue;
        }
        line = &sLines[serial % LINE_COUNT];
        if (line->serial == 0 || sFrame - line->lastSeen > 600) {
            best = serial;
            break;
        }
        if (sFrame - line->lastSeen >= bestAge) {
            bestAge = sFrame - line->lastSeen;
            best = serial;
        }
    }
    sLastSerial = best;
    sLines[best % LINE_COUNT].serial = best;
    return &sLines[best % LINE_COUNT];
}

PortTextLine* Port_TextLayer_Open(u8* canvas, int first, int end) {
    PortTextLine* line;
    PortTextLabel label;
    int i;

    if (end - first > TEXT_LINE_COLUMNS) {
        end = first + TEXT_LINE_COLUMNS;
    }
    if (end <= first || (line = Allocate()) == NULL) {
        return NULL;
    }
    line->lastSeen = sFrame;
    line->columns = end - first;
    line->count = 0;
    line->canvasPen = 0xffff;
    line->fit = 1;
    line->inset = 0;
    line->pen = line->runStart = line->runWidth = 0;
    for (i = 0; i < line->columns * 2; i++) {
        const u8* tile = canvas + (first * 2 + i) * TEXT_TILE_SIZE;
        if (Port_TextLayer_ReadLabel(tile, &label)) { /* the rest of an older line */
            memset(&line->art[i * TEXT_TILE_SIZE], label.paper * 0x11, TEXT_TILE_SIZE);
        } else {
            memcpy(&line->art[i * TEXT_TILE_SIZE], tile, TEXT_TILE_SIZE);
        }
    }
    line->paper = line->art[0] & 0xf;
    Port_TextLayer_Label(line, canvas, first);
    return line;
}

void Port_TextLayer_Shift(PortTextLine* line, float y) {
    int i;

    for (i = 0; i < line->count; i++) {
        line->shapes[i].y += y;
        Port_TextLayer_Bounds(&line->shapes[i]);
    }
}

void Port_TextLayer_Bounds(PortTextShape* shape) {
    const PortRtlOutline outline = Port_RtlOutline_Read(shape->shape);
    s32 x, y, minX = 0, maxX = 0, minY = 0, maxY = 0;
    u32 i;

    for (i = 0; i < outline.pointCount; i++) {
        Port_RtlOutline_Point(&outline, i, &x, &y);
        minX = i == 0 || x < minX ? x : minX;
        maxX = i == 0 || x > maxX ? x : maxX;
        minY = i == 0 || y < minY ? y : minY;
        maxY = i == 0 || y > maxY ? y : maxY;
    }
    shape->left = shape->x + minX * shape->scaleX;
    shape->right = shape->x + maxX * shape->scaleX;
    shape->top = shape->y - maxY * shape->scaleY;
    shape->bottom = shape->y - minY * shape->scaleY;
}

PortTextShape* Port_TextLayer_Add(PortTextLine* line, const u8* data, float x, float y, float scaleX, float scaleY,
                                  u8 ink, u8 layer) {
    PortTextShape* shape;

    if (line->count >= TEXT_LINE_SHAPES || data == NULL) {
        return NULL;
    }
    shape = &line->shapes[line->count++];
    *shape = (PortTextShape){ .shape = data, .x = x, .y = y, .ink = ink, .layer = layer };
    shape->scaleX = scaleX;
    shape->scaleY = scaleY;
    Port_TextLayer_Bounds(shape);
    return shape;
}

void Port_TextLayer_Touch(PortTextLine* line) {
    line->lastSeen = sFrame;
}

void Port_TextLayer_NextFrame(void) {
    sFrame++;
}

/* ---- pixels, for readers of video memory that cannot show outlines ---- */

/* How many of the 16 samples in a pixel the shape covers. */
static void Cover(const PortTextShape* shape, int left, int top, u8 counts[8][8]) {
    const PortRtlOutline outline = Port_RtlOutline_Read(shape->shape);
    u32 t;
    int i, x, y;

    for (t = 0; t < outline.triangleCount; t++) {
        const u8* corner = outline.triangles + t * 6;
        float px[3], py[3], minX = 32, maxX = 0, minY = 32, maxY = 0;
        for (i = 0; i < 3; i++) {
            s32 ux, uy;
            Port_RtlOutline_Point(&outline, corner[i * 2] | corner[i * 2 + 1] << 8, &ux, &uy);
            px[i] = (shape->x + ux * shape->scaleX - left) * 4;
            py[i] = (shape->y - uy * shape->scaleY - top) * 4;
            minX = fminf(minX, px[i]);
            maxX = fmaxf(maxX, px[i]);
            minY = fminf(minY, py[i]);
            maxY = fmaxf(maxY, py[i]);
        }
        minX = fmaxf(minX, 0);
        minY = fmaxf(minY, 0);
        for (y = (int)minY; y < 32 && y <= maxY; y++) {
            for (x = (int)minX; x < 32 && x <= maxX; x++) {
                float side[3];
                for (i = 0; i < 3; i++) {
                    const int n = (i + 1) % 3;
                    side[i] = (px[n] - px[i]) * (y + 0.5f - py[i]) - (py[n] - py[i]) * (x + 0.5f - px[i]);
                }
                if ((side[0] >= 0 && side[1] >= 0 && side[2] >= 0) || (side[0] <= 0 && side[1] <= 0 && side[2] <= 0)) {
                    counts[y / 4][x / 4]++;
                }
            }
        }
    }
}

void Port_TextLayer_FlattenLabel(const PortTextLabel* label, u8* tile) {
    const PortTextLine* line = label->line;
    const int left = label->column * 8, top = label->row * 8;
    int layer, x, y;
    u32 i;

    if (line == NULL) {
        memset(tile, label->paper * 0x11, TEXT_TILE_SIZE);
        return;
    }
    memcpy(tile, &line->art[(label->column * 2 + label->row) * TEXT_TILE_SIZE], TEXT_TILE_SIZE);
    for (layer = 0; layer < TEXT_LAYERS; layer++) {
        for (i = 0; i < label->count && i < line->count; i++) {
            const PortTextShape* shape = &line->shapes[i];
            u8 counts[8][8] = { { 0 } };
            if (shape->layer != layer || shape->right <= left || shape->left >= left + 8 || shape->bottom <= top ||
                shape->top >= top + 8) {
                continue;
            }
            Cover(shape, left, top, counts);
            for (y = 0; y < 8; y++) {
                for (x = 0; x < 8; x++) {
                    u8* pair = &tile[y * 4 + x / 2];
                    if (counts[y][x] >= 6) {
                        *pair = x & 1 ? (*pair & 0x0f) | shape->ink << 4 : (*pair & 0xf0) | shape->ink;
                    }
                }
            }
        }
    }
}

int Port_TextLayer_Flatten(u8* memory, size_t size) {
    PortTextLabel label;
    size_t at = 0;
    int changed = 0;

    while (at + TEXT_TILE_SIZE <= size) {
        if (Port_TextLayer_ReadLabel(memory + at, &label)) {
            Port_TextLayer_FlattenLabel(&label, memory + at);
            at += TEXT_TILE_SIZE;
            changed++;
        } else {
            at += 4; /* canvases in work RAM need not start on a multiple of 32 */
        }
    }
    return changed;
}
