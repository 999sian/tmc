#ifndef PORT_TEXT_LAYER_H
#define PORT_TEXT_LAYER_H

/* Text at window resolution, for translations that bring letter outlines
 * (docs/RTL-TEXT.md, "Outlines").
 *
 * The game's text code keeps working on its tiles, but a line of outlined
 * letters fills them with labels instead of pixels: 32 bytes that name the
 * line and the tile's place in it. The game copies tiles around, points maps
 * and sprites at them, scrolls and hides them, and the labels go along. When a
 * frame is presented, port_text_layer_frame.c finds the labels in video memory,
 * has the frame drawn without the letters, and works out where each line is and
 * which colours it has there. port_text_layer_draw.cpp then draws the letters
 * over the finished picture, after any upscaler, filter or shader.
 *
 * Nothing here runs, and no tile is ever labelled, unless the string table of
 * the current language brings outlines. */

#include "port_rtl_outline.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    TEXT_TILE_SIZE = 32,
    TEXT_LINE_COLUMNS = 32, /* tiles; a line is two tiles high */
    TEXT_LINE_HEIGHT = 16,
    TEXT_LINE_SHAPES = 320,
    TEXT_LAYERS = 4,
    TEXT_ROWS = 64, /* pixel rows a line or picture may have */
};

/* One letter, mark or edge of a line. Positions are in game pixels from the
 * line's top left corner, y down. */
typedef struct {
    const uint8_t* shape;   /* for Port_RtlOutline_Read */
    const uint8_t* rowInks; /* a colour for each pixel row, or NULL for `ink` */
    float x, y;             /* the shape's origin: left end, baseline */
    float left, right, top, bottom;
    float scaleX, scaleY; /* units to game pixels */
    uint8_t ink;
    uint8_t layer; /* lower ones are drawn first */
} PortTextShape;

typedef struct PortTextLine {
    uint32_t serial; /* 0: free */
    uint32_t lastSeen;
    int columns;
    int firstColumn; /* on the canvas it is being written on */
    uint8_t paper;
    uint16_t count; /* shapes so far */
    /* Pen of the text code: the canvas counts whole pixels, this one units. */
    uint16_t canvasPen;
    int32_t pen;
    int32_t runStart, runWidth; /* a left-to-right run inside a right-to-left line */
    float fit;                  /* below 1: a line that is too long for its box is narrowed */
    int32_t inset;              /* units the line moves in, so that its first letter does not lean over the edge */
    /* What the tiles hold apart from the letters: paper, icons, the choice arrow. */
    uint8_t art[TEXT_LINE_COLUMNS * 2 * TEXT_TILE_SIZE];
    PortTextShape shapes[TEXT_LINE_SHAPES];
} PortTextLine;

/* ---- the canvas side (port_text_layer.c) ---- */

/* Whether the present path can draw over the finished frame. While it cannot,
 * new text uses the 12-pixel font and existing labels turn into pixels. Call
 * once per frame. */
void Port_TextLayer_SetAvailable(bool available);
/* True when new text should be drawn as outlines. */
bool Port_TextLayer_IsOn(void);

/* The line whose label is in `tile`, or NULL. */
typedef struct {
    PortTextLine* line; /* NULL if the line is gone */
    int column, row;
    uint16_t count; /* shapes there were when the label was written */
    uint8_t paper;
} PortTextLabel;
bool Port_TextLayer_ReadLabel(const void* tile, PortTextLabel* label);

/* The line at tile column `column` of a canvas; `first` receives its first column. */
PortTextLine* Port_TextLayer_Find(const uint8_t* canvas, int column, int* first);
/* Turn canvas columns [first, end) into a new, empty line. */
PortTextLine* Port_TextLayer_Open(uint8_t* canvas, int first, int end);
/* Rewrite the labels after a change. */
void Port_TextLayer_Label(const PortTextLine* line, uint8_t* canvas, int first);
/* Move the letters that are there by `y` pixels. */
void Port_TextLayer_Shift(PortTextLine* line, float y);
/* NULL when the line is full. Bounds are filled in from the shape. */
PortTextShape* Port_TextLayer_Add(PortTextLine* line, const uint8_t* shape, float x, float y, float scaleX,
                                  float scaleY, uint8_t ink, uint8_t layer);
void Port_TextLayer_Bounds(PortTextShape* shape);
/* Call once per frame; lines that are still on screen or in memory are kept. */
void Port_TextLayer_Touch(PortTextLine* line);
void Port_TextLayer_NextFrame(void);

/* Forget every line; their shapes point into the ROM. */
void Port_TextLayer_Reset(void);
/* False as long as no line was ever drawn. */
bool Port_TextLayer_HasLines(void);

/* Put the pixels of a label's tile into `tile`. */
void Port_TextLayer_FlattenLabel(const PortTextLabel* label, uint8_t* tile);
/* Replace every label in a piece of memory with pixels, for readers that do not
 * know about them and for save states, which outlive the lines. Returns the
 * number of tiles changed. */
int Port_TextLayer_Flatten(uint8_t* memory, size_t size);

/* ---- words that are pictures (port_text_pictures.c) ---- */

/* A tile of such a picture. */
typedef struct {
    const PortTextShape* shapes; /* the whole word */
    const uint8_t* bare;         /* the tile without it */
    uint16_t count;
    int16_t x, y; /* of the tile in the picture */
} PortTextPictureTile;

/* `section` is the font block's outline section, already loaded by Port_RtlOutline_Load. */
bool Port_TextPictures_Load(const uint8_t* section, size_t size, const uint8_t* rom, size_t romSize);
void Port_TextPictures_Unload(void);
bool Port_TextPictures_Any(void);
/* Call `found` for each of the `count` tiles that belongs to a picture that is there as a whole. */
void Port_TextPictures_Find(const uint8_t* tiles, int count,
                            void (*found)(int tile, const PortTextPictureTile* picture));

/* ---- the screen side (port_text_layer_frame.c) ---- */

/* A rectangle of the frame in which the shapes of one kind have one colour. */
typedef struct {
    const PortTextShape* shapes;
    const uint8_t* rowInks; /* only shapes with this, `ink` and `layer` */
    uint16_t count;
    uint8_t ink, layer;
    int16_t originX, originY; /* of the shapes, in frame pixels */
    int16_t left, top, right, bottom;
    uint32_t color; /* ABGR; alpha below 255 while the text is blended with what is behind it */
} PortTextPatch;

/* Start a frame. If video memory holds any label, points the PPU at a copy
 * without them and returns true: Port_TextLayer_Render then draws the frame. */
bool Port_TextLayer_BeginFrame(void);
/* Leaves the frame without letters in virtuappu_frame_buffer and prepares the
 * patches. `correct` is applied to their colours; it may be NULL. */
void Port_TextLayer_Render(void (*correct)(uint32_t* colors, int count));
/* How much outlined text the last frame shows. `patches` may be NULL. */
size_t Port_TextLayer_GetPatches(const PortTextPatch** patches);
/* Give the PPU its real video memory back. */
void Port_TextLayer_EndFrame(void);

/* ---- drawing (port_text_layer_draw.cpp) ---- */

/* Draw the patches into ImGui's background list. The frame fills this rectangle. */
void Port_TextLayer_Draw(float x, float y, float width, float height, int frameWidth, int frameHeight);

#ifdef __cplusplus
}
#endif

#endif /* PORT_TEXT_LAYER_H */
