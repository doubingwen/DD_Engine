#version 450

layout(location = 0) in vec2 inPosition;
layout(location = 1) in vec3 inColor;

// 对应 triangle.frag 中 location = 0 的输入。
layout(location = 0) out vec3 vertexColor;

void main() {
    gl_Position = vec4(inPosition, 0.0, 1.0);
    vertexColor = inColor;
}
