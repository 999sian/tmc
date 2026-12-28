#include "port_text_layer_geometry.h"
#include "imgui.h"

using namespace PortTextLayer;

static void DrawShape(ImDrawList* draw, const PortTextShape& shape, Point origin, Point scale, ImU32 color) {
    const PortRtlOutline outline = Port_RtlOutline_Read(shape.shape);
    const int vertices = static_cast<int>(outline.pointCount) * 2;
    const int triangles = static_cast<int>(outline.triangleCount + outline.pointCount * 2);
    if (vertices == 0 || vertices > 0xffff)
        return;
    const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
    draw->PrimReserve(triangles * 3, vertices);
    const ImDrawIdx base = static_cast<ImDrawIdx>(draw->_VtxCurrentIdx);
    Build(
        shape, origin, scale,
        [&](const Vertex& v) {
            draw->PrimWriteVtx(ImVec2(v.x, v.y), white, v.solid ? color : color & ~IM_COL32_A_MASK);
        },
        [&](uint32_t a, uint32_t b, uint32_t c) {
            draw->PrimWriteIdx(static_cast<ImDrawIdx>(base + a));
            draw->PrimWriteIdx(static_cast<ImDrawIdx>(base + b));
            draw->PrimWriteIdx(static_cast<ImDrawIdx>(base + c));
        });
}

extern "C" void Port_TextLayer_Draw(float x, float y, float width, float height, int frameWidth, int frameHeight) {
    const PortTextPatch* patches;
    const size_t count = Port_TextLayer_GetPatches(&patches);
    if (count == 0 || !ImGui::GetCurrentContext() || width <= 0 || height <= 0 || frameWidth <= 0 || frameHeight <= 0)
        return;
    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    const Point scale = { width / frameWidth, height / frameHeight };
    // Patches meet on whole pixels, so that nothing is drawn twice or left out between them.
    const ImVec2 pixel = ImGui::GetIO().DisplayFramebufferScale;
    const auto snap = [](float value, float density) {
        return density > 0 ? std::floor(value * density + 0.5f) / density : std::floor(value + 0.5f);
    };
    for (size_t i = 0; i < count; ++i) {
        const PortTextPatch& patch = patches[i];
        const float top = y + patch.originY * scale.y;
        draw->PushClipRect(ImVec2(snap(x + patch.left * scale.x, pixel.x), snap(y + patch.top * scale.y, pixel.y)),
                           ImVec2(snap(x + patch.right * scale.x, pixel.x), snap(y + patch.bottom * scale.y, pixel.y)),
                           true);
        for (int k = 0; k < patch.count; ++k) {
            const PortTextShape& shape = patch.shapes[k];
            if (!Matches(patch, shape))
                continue;
            // The baseline falls on a whole pixel, so that the long joining strokes are sharp.
            const float base = shape.y * scale.y;
            DrawShape(draw, shape, { x + patch.originX * scale.x, snap(top + base, pixel.y) - base }, scale,
                      patch.color);
        }
        draw->PopClipRect();
    }
}
