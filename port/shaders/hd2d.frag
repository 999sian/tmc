#version 450
// Pure 2D-HD presentation shader inspired by Octopath Traveler (SDL_GPU Vulkan).
//
// Preserves The Minish Cap's crisp pixel art and calibrated palette WITHOUT
// 3D extrusion, double gamma, or blown-out highlights:
//   - Sharp-bilinear texel sampling (crisp pixels, zero non-integer shimmer)
//   - Two-ring selective halo bloom (tight core + soft outer glow above luma 0.80)
//   - Subtle diorama tilt-shift on the extreme top/bottom 15% (gameplay only)
//   - Gentle golden-hour atmospheric rim + cool-shadow / warm-highlight grading
//   - Soft animated floating golden motes in sunlit gameplay areas
//   - Mild radial cinematic vignette

layout(set = 2, binding = 0) uniform sampler2D uSource;
layout(set = 3, binding = 0) uniform FragParams {
    vec2 uViewportSize;
    vec2 uExtra; // x = elapsed time (seconds), y = mode (0 = gameplay, 1 = menu/title)
} params;

layout(location = 0) in  vec2 vTexCoord;
layout(location = 0) out vec4 oColor;

float luma(vec3 c) {
    return dot(c, vec3(0.2126, 0.7152, 0.0722));
}

// Sharp-bilinear coordinate mapping for clean pixel edges on any resolution.
vec2 sharpUv(vec2 uv, vec2 texSize, vec2 viewSize) {
    vec2 scale = max(viewSize / max(texSize, vec2(1.0)), vec2(1.0));
    vec2 texel = uv * texSize;
    vec2 texelFloor = floor(texel);
    vec2 centerDist = texel - texelFloor - 0.5;
    vec2 regionRange = 0.5 - 0.5 / scale;
    vec2 sharp = (centerDist - clamp(centerDist, -regionRange, regionRange)) * scale + 0.5;
    return (texelFloor + sharp) / texSize;
}

// Selective highlight extraction so dirt, straw roofs, and UI text stay clean.
vec3 bloomExtract(vec3 c) {
    float l = luma(c);
    float w = smoothstep(0.80, 0.98, l);
    return c * (w * w) * vec3(1.06, 1.00, 0.88);
}

float hash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float dustLayer(vec2 uv, float t, float scale, float speed) {
    vec2 p = uv * scale;
    p.x += sin(t * 0.24 + p.y * 0.55) * 0.28;
    p.y -= t * speed;
    vec2 id = floor(p);
    vec2 f = fract(p) - 0.5;
    float h = hash21(id);
    if (h < 0.90)
        return 0.0;
    vec2 offset = vec2(hash21(id + 13.7), hash21(id + 29.3)) - 0.5;
    float d = length(f - offset * 0.45);
    float twinkle = 0.45 + 0.55 * sin(t * 1.8 + h * 40.0);
    return (1.0 - smoothstep(0.0, 0.15, d)) * twinkle;
}

void main() {
    vec2 srcSize = vec2(textureSize(uSource, 0));
    vec2 invSrc = 1.0 / max(srcSize, vec2(1.0));
    vec2 uv = sharpUv(vTexCoord, srcSize, params.uViewportSize);
    float t = params.uExtra.x;
    bool isGameplay = (params.uExtra.y < 0.5);

    vec3 base = texture(uSource, uv).rgb;

    // 1. Subtle diorama tilt-shift on the extreme top/bottom 15% edges (gameplay only).
    //    Center 70% stays 100% pixel-sharp.
    float edgeDist = abs(vTexCoord.y - 0.5) * 2.0;
    float dof = isGameplay ? smoothstep(0.70, 1.0, edgeDist) : 0.0;
    vec3 col = base;
    if (dof > 0.001) {
        vec2 stepUv = invSrc * (1.0 + 1.6 * dof);
        vec3 b = base * 0.26;
        b += texture(uSource, uv + vec2( stepUv.x, 0.0)).rgb * 0.14;
        b += texture(uSource, uv + vec2(-stepUv.x, 0.0)).rgb * 0.14;
        b += texture(uSource, uv + vec2(0.0,  stepUv.y)).rgb * 0.14;
        b += texture(uSource, uv + vec2(0.0, -stepUv.y)).rgb * 0.14;
        b += texture(uSource, uv + vec2( stepUv.x,  stepUv.y)).rgb * 0.045;
        b += texture(uSource, uv + vec2(-stepUv.x,  stepUv.y)).rgb * 0.045;
        b += texture(uSource, uv + vec2( stepUv.x, -stepUv.y)).rgb * 0.045;
        b += texture(uSource, uv + vec2(-stepUv.x, -stepUv.y)).rgb * 0.045;
        col = mix(base, b, dof * 0.52);
    }

    // 2. Two-ring selective halo bloom (tight inner glow + wide soft atmospheric halo).
    const vec2 dirs[8] = vec2[8](
        vec2( 1.0,  0.0), vec2(-1.0,  0.0), vec2( 0.0,  1.0), vec2( 0.0, -1.0),
        vec2( 0.707,  0.707), vec2(-0.707,  0.707), vec2( 0.707, -0.707), vec2(-0.707, -0.707)
    );
    vec2 rInner = invSrc * 2.5;
    vec2 rOuter = invSrc * 7.5;
    vec3 innerBloom = vec3(0.0);
    vec3 outerBloom = vec3(0.0);
    for (int i = 0; i < 8; i++) {
        innerBloom += bloomExtract(texture(uSource, uv + dirs[i] * rInner).rgb);
        outerBloom += bloomExtract(texture(uSource, uv + dirs[i] * rOuter).rgb);
    }
    col += (innerBloom * (1.0 / 8.0)) * 0.16;
    col += (outerBloom * (1.0 / 8.0)) * 0.14;

    // 3. Gentle Octopath-style storybook grading (cool shadows, warm highlights, calmer neons).
    float l = luma(col);
    col = mix(vec3(l), col, 0.90);
    vec3 shadowTint = vec3(0.92, 0.95, 1.04);
    vec3 highTint   = vec3(1.04, 0.99, 0.91);
    col *= mix(shadowTint, highTint, smoothstep(0.14, 0.86, l));
    // Subtle golden-hour diagonal wash from top-left during gameplay.
    if (isGameplay) {
        float sunDiag = 1.0 - smoothstep(0.05, 0.95, vTexCoord.x * 0.65 + vTexCoord.y * 0.55);
        float sunMask = smoothstep(0.22, 0.78, l);
        col += vec3(1.0, 0.88, 0.64) * (sunDiag * sunMask * 0.045);
    }
    col *= 0.96;

    // 4. Subtle animated golden dust motes in sunlit gameplay areas.
    if (isGameplay) {
        float aspect = params.uViewportSize.x / max(params.uViewportSize.y, 1.0);
        vec2 duv = vec2(vTexCoord.x * aspect, vTexCoord.y);
        float dust = dustLayer(duv, t, 13.0, 0.032) * 0.62 + dustLayer(duv + 0.37, t, 21.0, 0.018) * 0.38;
        float sunMask = smoothstep(0.18, 0.72, l);
        col += vec3(1.0, 0.92, 0.72) * (dust * sunMask * 0.12);
    }

    // 5. Soft radial cinematic vignette.
    vec2 cd = (vTexCoord - 0.5) * vec2(1.08, 1.0);
    float vig = 1.0 - smoothstep(0.22, 0.78, dot(cd, cd)) * 0.28;
    col *= vig;

    oColor = vec4(clamp(col, 0.0, 1.0), 1.0);
}
