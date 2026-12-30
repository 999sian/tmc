#version 450
// Advanced pure 2D-HD presentation shader inspired by Octopath Traveler (SDL_GPU Vulkan).
//
// Keeps The Minish Cap's crisp pixel art intact in the focus band while adding
// dramatic miniature-diorama depth and atmosphere in pure 2D:
//   - Corrected sharp-bilinear sampling (center 60% stays razor-sharp)
//   - Subtle tactile luminance micro-relief on in-focus pixels
//   - Smooth 13-tap diorama tilt-shift bokeh (top/bottom 20%, gameplay only)
//   - Two-ring warm selective halo bloom (torches, windows, magic, glints)
//   - Soft animated diagonal volumetric sunbeams (gameplay only)
//   - Rich cool-indigo shadow / warm-amber highlight storybook S-curve grading
//   - Layered drifting golden bokeh dust motes (gameplay only)
//   - Cinematic miniature-stage radial vignette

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

// Corrected sharp-bilinear mapping: keeps texel interiors locked at texel centres.
vec2 sharpUv(vec2 uv, vec2 texSize, vec2 viewSize) {
    vec2 scale = max(viewSize / max(texSize, vec2(1.0)), vec2(1.0));
    vec2 texel = uv * texSize;
    vec2 texelFloor = floor(texel);
    vec2 centerDist = texel - texelFloor - 0.5;
    vec2 regionRange = 0.5 - 0.5 / scale;
    vec2 sharp = (centerDist - clamp(centerDist, -regionRange, regionRange)) * scale + 0.5;
    return (texelFloor + sharp) / texSize;
}

// Selective warm highlight extraction (glows windows, torches, magic without blowing out dirt/roofs).
vec3 bloomExtract(vec3 c) {
    float l = luma(c);
    float w = smoothstep(0.72, 0.96, l);
    return c * (w * w) * vec3(1.12, 1.00, 0.80);
}

// Subtle luminance S-curve that deepens shadows slightly without clipping whites.
vec3 storyContrast(vec3 c) {
    vec3 s = c * c * (3.0 - 2.0 * c);
    return mix(c, s, 0.34);
}

float hash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float bokehMotes(vec2 uv, float t, float scale, float speed, float radius) {
    vec2 p = uv * scale;
    p.x += sin(t * 0.25 + p.y * 0.65) * 0.32;
    p.y -= t * speed;
    vec2 id = floor(p);
    vec2 f = fract(p) - 0.5;
    float h = hash21(id);
    if (h < 0.86)
        return 0.0;
    vec2 offset = vec2(hash21(id + 13.7), hash21(id + 29.3)) - 0.5;
    float d = length(f - offset * 0.48);
    float twinkle = 0.35 + 0.65 * sin(t * (1.4 + h * 1.2) + h * 40.0);
    // Soft luminous disc with brighter core (bokeh feel).
    float disc = 1.0 - smoothstep(0.0, radius, d);
    float core = 1.0 - smoothstep(0.0, radius * 0.42, d);
    return (disc * 0.55 + core * 0.65) * twinkle;
}

void main() {
    vec2 srcSize = vec2(textureSize(uSource, 0));
    vec2 invSrc = 1.0 / max(srcSize, vec2(1.0));
    vec2 uv = sharpUv(vTexCoord, srcSize, params.uViewportSize);
    float t = params.uExtra.x;
    bool isGameplay = (params.uExtra.y < 0.5);

    vec3 base = texture(uSource, uv).rgb;

    // 1. Subtle tactile micro-contrast (emboss-free luminance sharpen) in focus band.
    float edgeDist = abs(vTexCoord.y - 0.5) * 2.0;
    float dof = isGameplay ? smoothstep(0.60, 1.0, edgeDist) : 0.0;
    vec3 col = base;
    if (dof < 0.35) {
        vec3 n = texture(uSource, uv + vec2(0.0, -invSrc.y)).rgb;
        vec3 s = texture(uSource, uv + vec2(0.0,  invSrc.y)).rgb;
        vec3 e = texture(uSource, uv + vec2( invSrc.x, 0.0)).rgb;
        vec3 w = texture(uSource, uv + vec2(-invSrc.x, 0.0)).rgb;
        vec3 localAvg = (n + s + e + w) * 0.25;
        float sharpWeight = (1.0 - dof / 0.35) * 0.16;
        col = clamp(base + (base - localAvg) * sharpWeight, 0.0, 1.0);
    }

    // 2. Smooth 13-tap diorama tilt-shift bokeh on top/bottom 20% (gameplay only).
    if (dof > 0.001) {
        vec2 step1 = invSrc * (1.2 + 2.6 * dof);
        vec2 step2 = step1 * 2.0;
        vec3 b = base * 0.18;
        b += texture(uSource, uv + vec2( step1.x, 0.0)).rgb * 0.10;
        b += texture(uSource, uv + vec2(-step1.x, 0.0)).rgb * 0.10;
        b += texture(uSource, uv + vec2(0.0,  step1.y)).rgb * 0.10;
        b += texture(uSource, uv + vec2(0.0, -step1.y)).rgb * 0.10;
        b += texture(uSource, uv + vec2( step1.x,  step1.y)).rgb * 0.06;
        b += texture(uSource, uv + vec2(-step1.x,  step1.y)).rgb * 0.06;
        b += texture(uSource, uv + vec2( step1.x, -step1.y)).rgb * 0.06;
        b += texture(uSource, uv + vec2(-step1.x, -step1.y)).rgb * 0.06;
        b += texture(uSource, uv + vec2( step2.x, 0.0)).rgb * 0.045;
        b += texture(uSource, uv + vec2(-step2.x, 0.0)).rgb * 0.045;
        b += texture(uSource, uv + vec2(0.0,  step2.y)).rgb * 0.045;
        b += texture(uSource, uv + vec2(0.0, -step2.y)).rgb * 0.045;
        col = mix(col, b, dof * 0.72);
    }

    // 3. Two-ring warm selective halo bloom (tight core + soft atmospheric spill).
    const vec2 dirs[8] = vec2[8](
        vec2( 1.0,  0.0), vec2(-1.0,  0.0), vec2( 0.0,  1.0), vec2( 0.0, -1.0),
        vec2( 0.707,  0.707), vec2(-0.707,  0.707), vec2( 0.707, -0.707), vec2(-0.707, -0.707)
    );
    vec2 rInner = invSrc * 3.0;
    vec2 rOuter = invSrc * 9.0;
    vec3 innerBloom = vec3(0.0);
    vec3 outerBloom = vec3(0.0);
    for (int i = 0; i < 8; i++) {
        innerBloom += bloomExtract(texture(uSource, uv + dirs[i] * rInner).rgb);
        outerBloom += bloomExtract(texture(uSource, uv + dirs[i] * rOuter).rgb);
    }
    col += (innerBloom * (1.0 / 8.0)) * 0.30;
    col += (outerBloom * (1.0 / 8.0)) * 0.24;

    // 4. Rich Octopath-style storybook grading (deep cool shadows, golden highlights).
    col = storyContrast(col);
    float l = luma(col);
    // Slightly calm neon greens/yellows while keeping rich storybook saturation.
    col = mix(vec3(l), col, 0.92);
    vec3 shadowTint = vec3(0.84, 0.88, 1.05);
    vec3 highTint   = vec3(1.06, 0.99, 0.86);
    col *= mix(shadowTint, highTint, smoothstep(0.10, 0.84, l));

    // 5. Soft animated diagonal sunbeams from top-left (gameplay only).
    if (isGameplay) {
        float diagCoord = vTexCoord.x * 0.82 - vTexCoord.y * 0.48;
        float shaft1 = 0.5 + 0.5 * sin(diagCoord * 13.0 + t * 0.14);
        float shaft2 = 0.5 + 0.5 * sin(diagCoord * 23.0 - t * 0.10 + 1.7);
        float shafts = pow(shaft1, 3.0) * 0.65 + pow(shaft2, 4.0) * 0.35;
        float falloff = 1.0 - smoothstep(0.0, 1.05, vTexCoord.x * 0.58 + vTexCoord.y * 0.68);
        float sunMask = smoothstep(0.16, 0.72, l);
        vec3 sunColor = vec3(1.00, 0.86, 0.56);
        // Gentle ambient golden wash + distinct drifting light rays.
        col += sunColor * (falloff * sunMask * (0.045 + shafts * 0.085));
    }

    // 6. Layered drifting golden bokeh dust motes (gameplay only).
    if (isGameplay) {
        float aspect = params.uViewportSize.x / max(params.uViewportSize.y, 1.0);
        vec2 duv = vec2(vTexCoord.x * aspect, vTexCoord.y);
        float nearMotes = bokehMotes(duv, t, 8.5, 0.036, 0.16) * 0.65;
        float farMotes  = bokehMotes(duv + 0.41, t * 0.8, 16.0, 0.022, 0.13) * 0.45;
        float motes = nearMotes + farMotes;
        float moteMask = smoothstep(0.10, 0.75, l);
        col += vec3(1.00, 0.90, 0.62) * (motes * moteMask * 0.22);
    }

    // 7. Cinematic miniature-stage vignette.
    vec2 cd = (vTexCoord - 0.5) * vec2(1.12, 1.04);
    float vig = 1.0 - smoothstep(0.18, 0.74, dot(cd, cd)) * 0.38;
    col *= vig;

    oColor = vec4(clamp(col, 0.0, 1.0), 1.0);
}
