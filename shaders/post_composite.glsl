#version 330 core
// Final image: upscale with FXAA + adaptive sharpen (sharing the same 5 taps) + ambient occlusion
// + bloom + sun rays + lens flare on a dusty lens + colour grading + film look + vignette
in vec2 uv;
out vec4 outColor;
uniform sampler2D scene;
uniform sampler2D bloom;
uniform sampler2D rays;
uniform vec2 uvScale;       // part of the scene texture that holds this frame
uniform vec2 sceneTexel;    // 1 / texture size
uniform int fxaa;
uniform float sharpen;
uniform float bloomIntensity;
uniform int useRays;
uniform vec3 rayColor;
uniform float vignette;
uniform float exposure;
uniform int rolloff;        // soft shoulder for highlights (used with eye adaptation)
uniform float contrast;
uniform float saturation;
uniform float warmth;
uniform float wobble;
uniform float time;

uniform sampler2D ao;        // r = ambient light that reaches the pixel (half resolution)
uniform vec2 aoUvScale;
uniform float aoStrength;    // 0: off
uniform sampler2D solidDepth; // depth of the solid world, which the occlusion was worked out from
uniform int aoSolidOnly;     // 1: whatever was drawn in front of it later (grass, trees, water) gets none

uniform sampler2D depth;     // to see whether the sun is behind something
uniform sampler2D dirt;      // smudges on the lens, lit up by bright light
uniform vec2 sunUV;
uniform float aspect;
uniform vec3 flareColor;     // sun colour x intensity; black: no flare
uniform float dirtAmount;

uniform float filmLook;      // 0 neutral .. 1 cinematic: cool shadows, warm highlights, film contrast
uniform float grain;
uniform float chroma;        // colour fringes towards the corners

vec3 S(vec2 u) { return textureLod(scene, min(u, uvScale - sceneTexel * 0.5), 0.0).rgb; }
float luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }

void main() {
    vec2 suv = uv;
    if (wobble > 0.0) suv += vec2(sin(uv.y * 18.0 + time * 1.7), cos(uv.x * 14.0 + time * 1.3)) * 0.0035;
    vec2 u = suv * uvScale;
    vec2 r = sceneTexel;
    vec3 M = S(u);
    vec3 c = M;
    if (fxaa == 1 || sharpen > 0.0) {
        vec3 NW = S(u + vec2(-r.x, -r.y)), NE = S(u + vec2(r.x, -r.y));
        vec3 SW = S(u + vec2(-r.x, r.y)), SE = S(u + vec2(r.x, r.y));
        float lNW = luma(NW), lNE = luma(NE), lSW = luma(SW), lSE = luma(SE), lM = luma(M);
        float lMin = min(lM, min(min(lNW, lNE), min(lSW, lSE)));
        float lMax = max(lM, max(max(lNW, lNE), max(lSW, lSE)));
        bool edge = fxaa == 1 && (lMax - lMin) > max(0.0312, lMax * 0.125);
        if (edge) {
            // FXAA: blur along the edge direction (compact version of Timothy Lottes' algorithm)
            vec2 dir = vec2(-((lNW + lNE) - (lSW + lSE)), ((lNW + lSW) - (lNE + lSE)));
            float reduce = max((lNW + lNE + lSW + lSE) * 0.03125, 1.0 / 128.0);
            dir = clamp(dir / (min(abs(dir.x), abs(dir.y)) + reduce), vec2(-8.0), vec2(8.0)) * r;
            vec3 a = 0.5 * (S(u - dir * (1.0 / 6.0)) + S(u + dir * (1.0 / 6.0)));
            vec3 b = a * 0.5 + 0.25 * (S(u - dir * 0.5) + S(u + dir * 0.5));
            float lB = luma(b);
            c = (lB < lMin || lB > lMax) ? a : b;
        } else if (sharpen > 0.0) {
            // Contrast-adaptive sharpening restores detail lost when rendering below native resolution
            vec3 mn = min(M, min(min(NW, NE), min(SW, SE))), mx = max(M, max(max(NW, NE), max(SW, SE)));
            vec3 amp = sqrt(clamp(min(mn, 2.0 - mx) / max(mx, 1e-4), 0.0, 1.0));
            vec3 w = -amp * mix(0.1, 0.18, sharpen);
            c = clamp((M + (NW + NE + SW + SE) * w) / (1.0 + 4.0 * w), 0.0, 1.5);
        }
    }

    // Lens: red and blue land slightly apart towards the corners
    if (chroma > 0.0) {
        vec2 dc = suv - 0.5;
        vec2 off = dc * dot(dc, dc) * chroma * 0.012 * uvScale;
        c.r += S(u + off).r - M.r;
        c.b += S(u - off).b - M.b;
    }

    // Corners, the ground under grass and eaves receive less light from the sky
    if (aoStrength > 0.0) {
        float open = clamp(texture(ao, min(suv, vec2(0.998)) * aoUvScale).r, 0.0, 1.0);
        if (aoSolidOnly == 1) {
            // The sea floor's shading must not show on the water above it, nor a wall's on a tree in front
            vec2 q = min(u, uvScale - sceneTexel * 0.5);
            if (textureLod(depth, q, 0.0).r < textureLod(solidDepth, q, 0.0).r - 1e-7) open = 1.0;
        }
        c *= mix(1.0, open, aoStrength);
    }

    vec3 glow = texture(bloom, u).rgb * bloomIntensity;
    if (useRays == 1) glow += texture(rays, u).rgb * rayColor;
    vec3 onLens = glow * 0.5;   // light that the dust on the lens catches

    // Sun in view: glare, the blue streak of an anamorphic lens, and reflections between the
    // lens elements, which line up through the centre of the picture
    if (flareColor.r + flareColor.g + flareColor.b > 0.002) {
        float seen = 0.0;
        for (int i = 0; i < 5; ++i) {
            vec2 q = sunUV + vec2(float(i % 3) - 1.0, float(i / 2) - 1.0) * vec2(0.008, 0.008 * aspect);
            bool inside = q.x > 0.0 && q.y > 0.0 && q.x < 1.0 && q.y < 1.0;
            seen += inside && textureLod(depth, q * uvScale, 0.0).r >= 0.99999 ? 0.2 : 0.0;
        }
        if (seen > 0.0) {
            vec2 d = (suv - sunUV) * vec2(aspect, 1.0);
            float r2 = dot(d, d);
            vec3 f = vec3(1.0, 0.94, 0.84) * (0.012 / (r2 * 40.0 + 0.012)) * 0.35;
            f += vec3(0.30, 0.52, 1.0) * exp(-abs(d.y) * 90.0) / (1.0 + d.x * d.x * 16.0) * 0.30;
            f += vec3(0.55, 0.70, 1.0) * exp(-abs(d.y) * 280.0) / (1.0 + d.x * d.x * 5.0) * 0.26;
            vec2 axis = vec2(0.5) - sunUV;
            // position along the axis, size, strength
            const vec3 ghost[5] = vec3[](vec3(0.45, 0.022, 0.10), vec3(0.75, 0.040, 0.07), vec3(1.25, 0.075, 0.05),
                                         vec3(1.62, 0.150, 0.035), vec3(2.05, 0.050, 0.06));
            const vec3 tint[5] = vec3[](vec3(0.6, 1.0, 0.7), vec3(1.0, 0.8, 0.5), vec3(0.7, 0.6, 1.0),
                                        vec3(0.5, 0.8, 1.0), vec3(1.0, 0.6, 0.7));
            for (int i = 0; i < 5; ++i) {
                vec2 g = (suv - (sunUV + axis * ghost[i].x)) * vec2(aspect, 1.0);
                float e = length(g) / ghost[i].y;
                f += tint[i] * ghost[i].z * 0.6 * smoothstep(1.0, 0.75, e) * (0.6 + 0.4 * e * e);
            }
            float ring = length(d) - 0.36;
            f += vec3(0.9, 0.7, 1.0) * exp(-ring * ring * 900.0) * 0.035;
            f *= flareColor * seen;
            glow += f;
            onLens += f * 2.0 + flareColor * seen * 0.05 / (1.0 + r2 * 6.0);
        }
    }
    // Dust and smudges on the lens light up where bright light falls on them
    c += glow + onLens * dirtAmount * texture(dirt, uv).r;

    // Grading
    c *= exposure * vec3(1.0 + warmth, 1.0, 1.0 - warmth);
    if (rolloff == 1) {
        const float k = 0.65;   // values above k approach 1 smoothly instead of clipping
        c = mix(c, k + (1.0 - k) * (1.0 - exp(-(c - k) / (1.0 - k))), step(vec3(k), c));
    }
    if (filmLook > 0.0) {
        // Shadows lean teal, highlights warm; then the S-curve of film stock, slightly bleached
        float l = luma(c);
        vec3 tone = mix(vec3(0.88, 1.00, 1.14), vec3(1.07, 1.01, 0.91), smoothstep(0.05, 0.60, l));
        c *= mix(vec3(1.0), tone, filmLook * 0.75);
        // Contrast from a dark grey upwards: brighter tones get brighter and the top rolls off
        // instead of clipping. Darker tones are left alone, or dim scenes lose their detail
        vec3 x = max(c, vec3(0.0));
        vec3 y = 0.20 * pow(max(x / 0.20, vec3(1.0)), vec3(1.0 + 0.16 * filmLook)) - max(0.20 - x, vec3(0.0));
        y = mix(y, 1.0 - exp(-(y - 0.7) / 0.3) * 0.3, step(vec3(0.7), y));
        c = y + vec3(0.004, 0.009, 0.016) * filmLook;   // blacks never quite reach black, and stay cool
        c = mix(vec3(luma(c)), c, 1.0 - 0.08 * filmLook);
    }
    c = mix(vec3(luma(c)), c, saturation);
    c = (c - 0.5) * contrast + 0.5;
    vec2 d = uv - 0.5;
    c *= 1.0 - (vignette + 0.15 * filmLook) * smoothstep(0.25, 0.85, dot(d, d) * 2.2);
    if (grain > 0.0) {
        // Film grain: strongest in the mid tones and shadows
        float n = fract(sin(dot(gl_FragCoord.xy + fract(time * 7.13) * vec2(37.0, 91.0), vec2(12.9898, 78.233))) * 43758.5453);
        c += (n - 0.5) * grain * (1.15 - clamp(luma(c), 0.0, 1.0));
    }
    // Dither (interleaved gradient noise) hides banding in sky gradients
    c += (fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) - 0.5) / 255.0;
    outColor = vec4(clamp(c, 0.0, 1.0), 1.0);
}
