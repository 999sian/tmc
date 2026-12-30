#version 450
// Sharp-bilinear presentation filter (SDL_GPU Vulkan).
//
// Keeps crisp pixel-art interiors like nearest-neighbor while softly
// interpolating only the 1-screen-pixel boundary between texels, eliminating
// scrolling shimmer at non-integer scales without adding black bars.
//
// Must be sampled with a LINEAR sampler.

layout(set = 2, binding = 0) uniform sampler2D uSource;
layout(set = 3, binding = 0) uniform FragParams {
    vec2 uViewportSize;
    vec2 uExtra;
} params;

layout(location = 0) in  vec2 vTexCoord;
layout(location = 0) out vec4 oColor;

void main() {
    vec2 texSize = vec2(textureSize(uSource, 0));
    vec2 texel = vTexCoord * texSize;
    vec2 texelFloor = floor(texel);
    vec2 centerDist = texel - texelFloor - 0.5;

    // Exact screen-pixel width of one source texel (falls back safely if tiny).
    vec2 scale = max(params.uViewportSize / max(texSize, vec2(1.0)), vec2(1.0));
    // Hold texel interiors strictly at their texel centre; blend only the 1-px edge.
    vec2 regionRange = 0.5 - 0.5 / scale;
    vec2 sharp = (centerDist - clamp(centerDist, -regionRange, regionRange)) * scale + 0.5;
    vec2 uv = (texelFloor + sharp) / texSize;

    oColor = texture(uSource, uv);
}
