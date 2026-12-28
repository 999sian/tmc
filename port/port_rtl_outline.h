#ifndef PORT_RTL_OUTLINE_H
#define PORT_RTL_OUTLINE_H

/* Letter shapes for right-to-left text: ready-made triangle meshes from the
 * translation's font block (docs/RTL-TEXT.md, "Outlines"). port_text_layer.c
 * decides where they go. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const uint8_t* contourSizes; /* u16 each: points per closed contour */
    const uint8_t* points;       /* s16 x, y each, y up from the baseline */
    const uint8_t* triangles;    /* three u16 point numbers each */
    uint32_t contourCount;
    uint32_t pointCount;
    uint32_t triangleCount;
} PortRtlOutline;

/* Take over a font block's outline section. Returns false, and stays empty, if
 * anything in it is out of bounds. `anchorCount` is the number of mark places. */
bool Port_RtlOutline_Load(const uint8_t* section, size_t size, uint32_t anchorCount);
void Port_RtlOutline_Unload(void);

/* Units per game pixel, or 0 without outlines. */
uint32_t Port_RtlOutline_Units(void);
/* Units from the top of a 16-pixel line down to the baseline. */
uint32_t Port_RtlOutline_Baseline(void);

/* Width of a character in units and its shape (NULL for a space), or false if it
 * has no outline. */
bool Port_RtlOutline_Find(uint32_t code, int32_t* advance, const uint8_t** shape);
/* Where a mark goes on letter `anchor`, in units from its left end and baseline. */
bool Port_RtlOutline_GetAnchor(uint32_t anchor, bool below, int32_t* x, int32_t* y);

/* A shape is checked once, when its section is loaded. */
bool Port_RtlOutline_ShapeIsValid(const uint8_t* section, size_t size, uint32_t offset);
PortRtlOutline Port_RtlOutline_Read(const uint8_t* shape);
void Port_RtlOutline_Point(const PortRtlOutline* outline, uint32_t index, int32_t* x, int32_t* y);

#ifdef __cplusplus
}
#endif

#endif /* PORT_RTL_OUTLINE_H */
