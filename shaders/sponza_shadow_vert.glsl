#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 3) in vec2 aUV;
uniform mat4 lightViewProj;
uniform mat4 model;
out vec2 UV;

void main() {
    UV = aUV;
    gl_Position = lightViewProj * model * vec4(aPos, 1.0);
}
