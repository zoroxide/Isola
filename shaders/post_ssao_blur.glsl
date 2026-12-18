#version 330 core
// 4x4 blur of the ambient occlusion that does not smear across depth edges
in vec2 uv;
out vec4 outColor;
uniform sampler2D src;      // r = occlusion, g = distance
uniform vec2 uvScale;
uniform vec2 texel;
void main() {
    vec2 u = uv * uvScale;
    float centre = textureLod(src, u, 0.0).g;
    float sum = 0.0, weight = 0.0;
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) {
            vec2 q = clamp(u + (vec2(x, y) - 1.5) * texel, vec2(0.0), uvScale - texel * 0.5);
            vec2 s = textureLod(src, q, 0.0).rg;
            float w = 1.0 / (1.0 + abs(s.g - centre) * 40.0 / max(centre, 1.0));
            if (!(s.r >= 0.0 && s.r <= 1.0) || !(w > 0.0)) continue;   // invalid sample
            sum += s.r * w;
            weight += w;
        }
    outColor = vec4(weight > 0.0 ? sum / weight : 1.0, centre, 0.0, 1.0);
}
