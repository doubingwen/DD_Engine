#version 450

layout(location = 0) in vec3 vertexColor; // 接收顶点着色器输出的颜色。
layout(location = 0) out vec4 outColor;   // 写到第 0 个颜色附件。

void main() {
    outColor = vec4(vertexColor, 1.0);
}
