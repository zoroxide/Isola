#version 330 core
// A static model (the Sponza palace, the buildings of the old town), stored in its own space and
// placed in the world by `model` (a rotation about Y and a translation)
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in vec4 aTangent;   // xyz, w = bitangent sign
layout (location = 3) in vec2 aUV;
layout (location = 4) in vec4 aColor;     // multiplies the base colour (white when the file has none)

uniform mat4 viewProj;
uniform mat4 model;

out vec3 FragPos;
out vec3 Normal;
out vec4 Tangent;
out vec2 UV;
out vec3 Tint;

void main() {
    vec4 world = model * vec4(aPos, 1.0);
    FragPos = world.xyz;
    Normal = mat3(model) * aNormal;
    Tangent = vec4(mat3(model) * aTangent.xyz, aTangent.w);
    UV = aUV;
    Tint = aColor.rgb;
    gl_Position = viewProj * world;
}
