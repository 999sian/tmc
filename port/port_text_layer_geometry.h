#pragma once
#include "port_text_layer.h"
#include <cmath>
#include <cstdint>

namespace PortTextLayer {
struct Point {
    float x, y;
};

struct Vertex {
    float x, y;
    bool solid; // false: the transparent side of the one-pixel edge
};

// Emit a shape as triangles in screen pixels, with a one-pixel soft edge.
// Vertices come in pairs, inner and outer, one pair per outline point.
// Outer contours run counter-clockwise with y up, holes clockwise, so the
// outside is always on the right.
template <typename AddVertex, typename AddTriangle>
void Build(const PortTextShape& shape, Point origin, Point scale, AddVertex addVertex, AddTriangle addTriangle) {
    const PortRtlOutline outline = Port_RtlOutline_Read(shape.shape);
    const auto read = [](const uint8_t* p) { return static_cast<uint32_t>(p[0] | p[1] << 8); };
    const auto point = [&](uint32_t i) {
        int32_t x, y;
        Port_RtlOutline_Point(&outline, i, &x, &y);
        return Point{ origin.x + (shape.x + x * shape.scaleX) * scale.x,
                      origin.y + (shape.y - y * shape.scaleY) * scale.y };
    };
    const auto normal = [](Point a, Point b) {
        const float dx = b.x - a.x, dy = b.y - a.y, length = std::sqrt(dx * dx + dy * dy);
        return length > 0 ? Point{ -dy / length, dx / length } : Point{ 0, 0 };
    };
    uint32_t first = 0;
    for (uint32_t contour = 0; contour < outline.contourCount; ++contour) {
        const uint32_t size = read(outline.contourSizes + contour * 2);
        for (uint32_t i = 0; i < size; ++i) {
            const uint32_t next = first + (i + 1) % size;
            const Point p = point(first + i);
            const Point before = normal(point(first + (i + size - 1) % size), p), after = normal(p, point(next));
            float nx = (before.x + after.x) * 0.5f, ny = (before.y + after.y) * 0.5f;
            const float square = nx * nx + ny * ny;
            const float stretch = square > 0.25f ? 0.5f / square : 2.0f; // no long spikes on sharp corners
            nx *= stretch;
            ny *= stretch;
            addVertex(Vertex{ p.x - nx, p.y - ny, true });
            addVertex(Vertex{ p.x + nx, p.y + ny, false });
            addTriangle((first + i) * 2, next * 2, next * 2 + 1);
            addTriangle((first + i) * 2, next * 2 + 1, (first + i) * 2 + 1);
        }
        first += size;
    }
    for (uint32_t i = 0; i < outline.triangleCount; ++i) {
        const uint8_t* p = outline.triangles + i * 6;
        addTriangle(read(p) * 2, read(p + 2) * 2, read(p + 4) * 2);
    }
}

// Whether a patch shows this shape.
inline bool Matches(const PortTextPatch& patch, const PortTextShape& shape) {
    return shape.layer == patch.layer && shape.rowInks == patch.rowInks &&
           (shape.rowInks != nullptr || shape.ink == patch.ink) && shape.left - 1 < patch.right - patch.originX &&
           shape.right + 1 > patch.left - patch.originX && shape.top - 1 < patch.bottom - patch.originY &&
           shape.bottom + 1 > patch.top - patch.originY;
}
} // namespace PortTextLayer
