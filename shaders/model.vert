#version 450

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec2 inUV;
layout(location = 0) out vec2 uv;

layout(push_constant, column_major) uniform ObjectTransform {
    mat4 M;
};

layout(set = 1, binding = 0, std140, column_major) uniform Camera {
    mat4 V;
    mat4 P;
};

void main() {
    gl_Position = P * V * M * vec4(inPosition, 1.0);
    uv = inUV;
}
