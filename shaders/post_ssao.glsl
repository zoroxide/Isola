#version 330 core
// Screen-space ambient occlusion at half resolution: how much of the hemisphere above each
// pixel is blocked by nearby geometry. r = light that still gets in (1 open, 0 closed),
// g = distance from the camera (for the depth-aware blur).
in vec2 uv;
out vec4 outColor;
uniform sampler2D depth;
uniform vec2 sceneSize;    // size in texels of the part of the depth texture that holds this frame
uniform mat4 proj;
uniform mat4 invProj;
uniform float radius;      // metres

// View-space position of a depth texel. Always whole texels, read with texelFetch, and placed
// at that texel's own centre: this pass runs at half resolution, so its pixel centres lie exactly
// on the border between four depth texels, where a filtered lookup picks one of them by rounding.
// Whole rows and columns then get the wrong neighbour and show as straight lines on the screen.
vec3 viewPosAt(ivec2 t) {
    t = clamp(t, ivec2(0), ivec2(sceneSize) - 1);
    float d = texelFetch(depth, t, 0).r;
    vec2 s = (vec2(t) + 0.5) / sceneSize;
    vec4 p = invProj * vec4(s * 2.0 - 1.0, d * 2.0 - 1.0, 1.0);
    return p.xyz / p.w;
}
vec3 viewPos(vec2 s) { return viewPosAt(ivec2(floor(s * sceneSize))); }

// Points in the unit hemisphere around +z, more of them close to the centre
const int N = 10;
const vec3 KERNEL[N] = vec3[](
    vec3( 0.16,  0.07, 0.13), vec3(-0.11,  0.22, 0.18), vec3( 0.27, -0.19, 0.24), vec3(-0.30, -0.13, 0.30),
    vec3( 0.05, -0.42, 0.33), vec3( 0.44,  0.30, 0.38), vec3(-0.42,  0.41, 0.42), vec3(-0.62, -0.33, 0.36),
    vec3( 0.35, -0.66, 0.44), vec3( 0.71,  0.19, 0.58));

void main() {
    ivec2 here = ivec2(gl_FragCoord.xy) * 2;   // the depth texel this half-resolution pixel stands for
    float d = texelFetch(depth, min(here, ivec2(sceneSize) - 1), 0).r;
    if (d >= 0.99999) { outColor = vec4(1.0, 4000.0, 0.0, 1.0); return; }   // sky
    vec3 P = viewPosAt(here);
    float dist = -P.z;
    if (dist > 140.0) { outColor = vec4(1.0, dist, 0.0, 1.0); return; }

    // Surface normal from the depth of the neighbours, taking the nearer one of each pair so
    // that edges don't bend it
    vec3 l = viewPosAt(here - ivec2(1, 0)), r = viewPosAt(here + ivec2(1, 0));
    vec3 b = viewPosAt(here - ivec2(0, 1)), u = viewPosAt(here + ivec2(0, 1));
    vec3 dx = abs(l.z - P.z) < abs(r.z - P.z) ? P - l : r - P;
    vec3 dy = abs(b.z - P.z) < abs(u.z - P.z) ? P - b : u - P;
    vec3 n = cross(dx, dy);
    float nLen = length(n);
    if (!(nLen > 0.0)) { outColor = vec4(1.0, dist, 0.0, 1.0); return; }   // no usable surface here
    n /= nLen;

    // Turn the kernel by a different angle at each pixel (the blur removes the pattern)
    float a = 6.2831853 * fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    vec3 tangent = normalize(cross(n, abs(n.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0)));
    vec3 bitangent = cross(n, tangent);
    vec3 T = tangent * cos(a) + bitangent * sin(a);
    vec3 B = cross(n, T);

    // A little wider further away, so that houses and rocks in the middle distance keep their shading
    float rad = radius * (1.0 + dist * 0.04);
    float occluded = 0.0;
    for (int i = 0; i < N; ++i) {
        vec3 S = P + (T * KERNEL[i].x + B * KERNEL[i].y + n * KERNEL[i].z) * rad;
        vec4 c = proj * vec4(S, 1.0);
        if (c.w <= 0.0) continue;   // behind the camera
        vec2 s = c.xy / c.w * 0.5 + 0.5;
        if (s.x < 0.0 || s.y < 0.0 || s.x > 1.0 || s.y > 1.0) continue;
        // The surface that is really there in that direction, as seen from this pixel
        vec3 V = viewPos(s) - P;
        float d2 = dot(V, V);
        if (d2 < 1e-8) continue;
        // It only counts when it rises clearly above this pixel's own surface. Comparing depths
        // instead (is the sample point behind something?) shades the surface with itself: the
        // facets of the terrain mesh and the steps of the depth buffer then show as dark lines
        // that crawl whenever the camera moves
        float rise = dot(n, V) * inversesqrt(d2);
        occluded += max(rise - 0.3, 0.0) * clamp(1.0 - d2 / (rad * rad * 2.25), 0.0, 1.0);
    }
    float open = clamp(1.0 - occluded / float(N) * 4.5, 0.0, 1.0);
    open = mix(pow(open, 1.5), 1.0, smoothstep(70.0, 140.0, dist));   // fades into the haze
    if (!(open >= 0.0 && open <= 1.0)) open = 1.0;   // never let an invalid value reach the blur
    outColor = vec4(open, dist, 0.0, 1.0);
}
