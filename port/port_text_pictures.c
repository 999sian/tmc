/* Words that the game keeps as pictures, such as menu banners and HUD actions
 * (docs/RTL-TEXT.md, "Pictures"). A translation has its own pixel pictures in
 * the ROM; with these records the port recognises their tiles in video memory
 * and draws the word as outlines instead. */
#include "port_text_layer.h"
#include <stdlib.h>
#include <string.h>

enum {
    HEADER_SIZE = 16,
    RECORD_SIZE = 8,
    TILE_SIZE = 16,
    SHAPE_SIZE = 12,
    PICTURE_LIMIT = 256,
    BUCKETS = 256,
    NUMBER_LIMIT = 1024,
};

typedef struct {
    const uint8_t* rom;
    PortTextPictureTile show;
    uint16_t number; /* tiles after the picture's first */
} Tile;

typedef struct {
    Tile* tiles;
    PortTextShape* shapes;
    uint16_t tileCount, shapeCount;
    uint16_t key;  /* the tile to look for */
    uint16_t next; /* 1-based picture with the same hash */
} Picture;

static Picture* sPictures;
static uint32_t sPictureCount;
static uint16_t sBuckets[BUCKETS]; /* 1-based */
static const uint8_t sBlank[TEXT_TILE_SIZE];

static uint32_t Read16(const uint8_t* p) {
    return p[0] | p[1] << 8;
}

static uint32_t Read32(const uint8_t* p) {
    return Read16(p) | Read16(p + 2) << 16;
}

static uint32_t Hash(const uint8_t* tile) {
    uint32_t hash = 0, i;
    for (i = 0; i < TEXT_TILE_SIZE; i += 4) {
        hash = (hash ^ Read32(tile + i)) * 0x9e3779b1u;
        hash ^= hash >> 15;
    }
    return hash % BUCKETS;
}

void Port_TextPictures_Unload(void) {
    uint32_t i;
    for (i = 0; i < sPictureCount; i++) {
        free(sPictures[i].tiles);
        free(sPictures[i].shapes);
    }
    free(sPictures);
    sPictures = NULL;
    sPictureCount = 0;
    memset(sBuckets, 0, sizeof(sBuckets));
}

/* How far a tile is from being a single colour; blank ones are everywhere. */
static int Variety(const uint8_t* tile) {
    int i, changes = 0;
    for (i = 1; i < TEXT_TILE_SIZE; i++) {
        changes += tile[i] != tile[i - 1];
    }
    return changes;
}

static bool RowInksAreValid(const uint8_t* section, size_t size, uint32_t offset) {
    uint32_t i;
    if (offset == 0) {
        return true;
    }
    if (offset > size || size - offset < TEXT_ROWS) {
        return false;
    }
    for (i = 0; i < TEXT_ROWS && section[offset + i] <= 15; i++) {}
    return i == TEXT_ROWS;
}

static bool LoadPicture(Picture* picture, const uint8_t* section, size_t size, uint32_t offset, const uint8_t* rom,
                        size_t romSize) {
    const float pixel = 1.0f / Port_RtlOutline_Units();
    const uint8_t* p;
    uint32_t i, best = 0;

    if (offset > size || size - offset < RECORD_SIZE) {
        return false;
    }
    p = section + offset;
    picture->tileCount = Read16(p);
    picture->shapeCount = Read16(p + 2);
    if (picture->tileCount == 0 || (size_t)picture->tileCount * TILE_SIZE + (size_t)picture->shapeCount * SHAPE_SIZE >
                                       size - offset - RECORD_SIZE) {
        return false;
    }
    picture->tiles = calloc(picture->tileCount, sizeof(*picture->tiles));
    picture->shapes = calloc(picture->shapeCount + 1, sizeof(*picture->shapes));
    if (picture->tiles == NULL || picture->shapes == NULL) {
        return false;
    }
    p += RECORD_SIZE;
    for (i = 0; i < picture->tileCount; i++, p += TILE_SIZE) {
        const uint32_t at = Read32(p + 8), bare = Read32(p + 12);
        Tile* tile = &picture->tiles[i];
        if (at > romSize || romSize - at < TEXT_TILE_SIZE || bare > size || size - bare < TEXT_TILE_SIZE ||
            Read16(p + 4) >= NUMBER_LIMIT) {
            return false;
        }
        tile->rom = rom + at;
        tile->number = Read16(p + 4);
        tile->show.x = (int16_t)Read16(p);
        tile->show.y = (int16_t)Read16(p + 2);
        tile->show.bare = bare != 0 ? section + bare : sBlank;
        tile->show.shapes = picture->shapes;
        tile->show.count = picture->shapeCount;
        if (Variety(tile->rom) > Variety(picture->tiles[best].rom)) {
            best = i;
        }
    }
    picture->key = best;
    for (i = 0; i < picture->shapeCount; i++, p += SHAPE_SIZE) {
        const uint32_t shape = Read32(p), rowInks = Read32(p + 4);
        PortTextShape* out = &picture->shapes[i];
        if (shape == 0 || !Port_RtlOutline_ShapeIsValid(section, size, shape) ||
            !RowInksAreValid(section, size, rowInks) || p[8] > 15 || p[9] >= TEXT_LAYERS) {
            return false;
        }
        out->shape = section + shape;
        out->rowInks = rowInks != 0 ? section + rowInks : NULL;
        out->ink = p[8];
        out->layer = p[9];
        out->x = (int16_t)Read16(p + 10);
        out->scaleX = out->scaleY = pixel;
        Port_TextLayer_Bounds(out);
    }
    return true;
}

bool Port_TextPictures_Load(const uint8_t* section, size_t size, const uint8_t* rom, size_t romSize) {
    uint32_t start, count, i;

    Port_TextPictures_Unload();
    if (size < HEADER_SIZE || Port_RtlOutline_Units() == 0) {
        return false;
    }
    start = Read16(section + 14) * 16;
    if (start == 0 || start > size || size - start < 4) {
        return false;
    }
    count = Read32(section + start);
    if (count > PICTURE_LIMIT || count * 4 > size - start - 4) {
        return false;
    }
    sPictures = calloc(count + 1, sizeof(*sPictures));
    if (sPictures == NULL) {
        return false;
    }
    sPictureCount = count;
    for (i = 0; i < count; i++) {
        Picture* picture = &sPictures[i];
        uint16_t* bucket;
        if (!LoadPicture(picture, section, size, Read32(section + start + 4 + i * 4), rom, romSize)) {
            Port_TextPictures_Unload();
            return false;
        }
        bucket = &sBuckets[Hash(picture->tiles[picture->key].rom)];
        picture->next = *bucket;
        *bucket = i + 1;
    }
    return count != 0;
}

bool Port_TextPictures_Any(void) {
    return sPictureCount != 0;
}

void Port_TextPictures_Find(const uint8_t* tiles, int count,
                            void (*found)(int tile, const PortTextPictureTile* picture)) {
    int at;

    if (sPictureCount == 0) {
        return;
    }
    for (at = 0; at < count; at++) {
        uint32_t next = sBuckets[Hash(tiles + at * TEXT_TILE_SIZE)];
        while (next != 0) {
            const Picture* picture = &sPictures[next - 1];
            const int first = at - picture->tiles[picture->key].number;
            uint32_t i;
            for (i = 0; i < picture->tileCount && first >= 0; i++) {
                const int tile = first + picture->tiles[i].number;
                if (tile >= count ||
                    memcmp(tiles + tile * TEXT_TILE_SIZE, picture->tiles[i].rom, TEXT_TILE_SIZE) != 0) {
                    break;
                }
            }
            if (i == picture->tileCount) {
                for (i = 0; i < picture->tileCount; i++) {
                    found(first + picture->tiles[i].number, &picture->tiles[i].show);
                }
                break;
            }
            next = picture->next;
        }
    }
}
