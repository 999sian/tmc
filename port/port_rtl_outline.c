#include "port_rtl_outline.h"
#include <string.h>

enum { HEADER_SIZE = 16, ENTRY_SIZE = 8, ANCHOR_SIZE = 8, SHAPE_HEADER_SIZE = 8 };

static const uint8_t sMagic[8] = { 'R', 'T', 'L', 'O', 'U', 'T', 'L', 1 };

static struct {
    const uint8_t* section; /* NULL: no outlines */
    const uint8_t* entries; /* { u16 code, s16 advance, u32 offset }, sorted by code */
    const uint8_t* anchors; /* { s16 x, y above, x, y below } */
    uint32_t entryCount;
    uint32_t anchorCount;
    uint32_t units;
    uint32_t baseline;
} sOutlines;

static uint32_t Read16(const uint8_t* p) {
    return p[0] | p[1] << 8;
}

static int32_t ReadSigned16(const uint8_t* p) {
    return (int16_t)Read16(p);
}

static uint32_t Read32(const uint8_t* p) {
    return Read16(p) | Read16(p + 2) << 16;
}

PortRtlOutline Port_RtlOutline_Read(const uint8_t* shape) {
    PortRtlOutline outline = { 0 };

    if (shape != NULL) {
        outline.contourCount = Read16(shape);
        outline.pointCount = Read16(shape + 2);
        outline.triangleCount = Read16(shape + 4);
        outline.contourSizes = shape + SHAPE_HEADER_SIZE;
        outline.points = outline.contourSizes + outline.contourCount * 2;
        outline.triangles = outline.points + outline.pointCount * 4;
    }
    return outline;
}

void Port_RtlOutline_Point(const PortRtlOutline* outline, uint32_t index, int32_t* x, int32_t* y) {
    *x = ReadSigned16(outline->points + index * 4);
    *y = ReadSigned16(outline->points + index * 4 + 2);
}

/* Every number a drawing loop relies on is checked here, once. */
bool Port_RtlOutline_ShapeIsValid(const uint8_t* section, size_t size, uint32_t offset) {
    const uint8_t* p = section + offset;
    uint32_t contours, points, triangles, total = 0, i;

    if (offset == 0) {
        return true;
    }
    if (offset > size || size - offset < SHAPE_HEADER_SIZE) {
        return false;
    }
    contours = Read16(p);
    points = Read16(p + 2);
    triangles = Read16(p + 4);
    p += SHAPE_HEADER_SIZE;
    if (contours * 2 + points * 4 + triangles * 6 > size - offset - SHAPE_HEADER_SIZE) {
        return false;
    }
    for (i = 0; i < contours; i++, p += 2) {
        if (Read16(p) < 3) {
            return false;
        }
        total += Read16(p);
    }
    if (total != points) {
        return false;
    }
    p += points * 4;
    for (i = 0; i < triangles * 3; i++, p += 2) {
        if (Read16(p) >= points) {
            return false;
        }
    }
    return true;
}

void Port_RtlOutline_Unload(void) {
    memset(&sOutlines, 0, sizeof(sOutlines));
}

bool Port_RtlOutline_Load(const uint8_t* section, size_t size, uint32_t anchorCount) {
    uint32_t units, entryCount, i;
    const uint8_t* entries;

    Port_RtlOutline_Unload();
    if (size < HEADER_SIZE || memcmp(section, sMagic, sizeof(sMagic)) != 0) {
        return false;
    }
    units = Read16(section + 8);
    entryCount = Read16(section + 12);
    if (units == 0 || HEADER_SIZE + entryCount * ENTRY_SIZE + anchorCount * ANCHOR_SIZE > size) {
        return false;
    }
    entries = section + HEADER_SIZE;
    for (i = 0; i < entryCount; i++) {
        const uint8_t* entry = &entries[i * ENTRY_SIZE];
        if ((i != 0 && Read16(entry) <= Read16(entry - ENTRY_SIZE)) ||
            !Port_RtlOutline_ShapeIsValid(section, size, Read32(entry + 4))) {
            return false;
        }
    }
    sOutlines.section = section;
    sOutlines.entries = entries;
    sOutlines.anchors = entries + entryCount * ENTRY_SIZE;
    sOutlines.entryCount = entryCount;
    sOutlines.anchorCount = anchorCount;
    sOutlines.units = units;
    sOutlines.baseline = Read16(section + 10);
    return true;
}

uint32_t Port_RtlOutline_Units(void) {
    return sOutlines.units;
}

uint32_t Port_RtlOutline_Baseline(void) {
    return sOutlines.baseline;
}

static const uint8_t* FindEntry(uint32_t code) {
    uint32_t low = 0, high = sOutlines.entryCount;

    while (low < high) {
        const uint32_t middle = (low + high) / 2;
        const uint8_t* entry = &sOutlines.entries[middle * ENTRY_SIZE];
        const uint32_t found = Read16(entry);
        if (found == code) {
            return entry;
        }
        if (found < code) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return NULL;
}

bool Port_RtlOutline_Find(uint32_t code, int32_t* advance, const uint8_t** shape) {
    const uint8_t* entry = FindEntry(code);
    uint32_t offset;

    if (entry == NULL) {
        return false;
    }
    offset = Read32(entry + 4);
    *advance = ReadSigned16(entry + 2);
    *shape = offset != 0 ? sOutlines.section + offset : NULL;
    return true;
}

bool Port_RtlOutline_GetAnchor(uint32_t anchor, bool below, int32_t* x, int32_t* y) {
    const uint8_t* place;

    if (anchor >= sOutlines.anchorCount) {
        return false;
    }
    place = &sOutlines.anchors[anchor * ANCHOR_SIZE + (below ? 4 : 0)];
    *x = ReadSigned16(place);
    *y = ReadSigned16(place + 2);
    return true;
}
