#version 450

layout(location = 0) in vec2 uv;
layout(set = 0, binding = 0) uniform sampler2D baseColor;
layout(location = 0) out vec4 outColor;

// 前 64 字节由顶点着色器的模型矩阵 M 使用。
layout(push_constant, std430) uniform DirectionalLightConstants {
    layout(offset = 64) vec3 direction;
    float intensity;
    vec3 color;
} light;

void main() {
    outColor = texture(baseColor, uv);
}
