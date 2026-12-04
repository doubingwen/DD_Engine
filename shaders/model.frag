#version 450

layout(location = 0) in vec2 uv;
layout(set = 0, binding = 0) uniform sampler2D baseColor;
layout(set = 0, binding = 1) uniform sampler2D normalMap;
layout(set = 0, binding = 2) uniform sampler2D ormMap;
layout(location = 0) out vec4 outColor;

// 前 64 字节由顶点着色器的模型矩阵 M 使用。
layout(push_constant, std430) uniform DirectionalLightConstants {
    layout(offset = 64) vec3 direction;
    float intensity;
    vec3 color;
} light;

void main() {
    vec4 albedo = texture(baseColor, uv);
    // 法线贴图编码在 [0, 1]，解码后仍在切线空间。
    vec3 tangentNormal = normalize(texture(normalMap, uv).rgb * 2.0 - 1.0);
    vec3 orm = texture(ormMap, uv).rgb;
    float occlusion = orm.r;
    float roughness = orm.g;
    float metallic = orm.b;

    outColor = albedo;
}
