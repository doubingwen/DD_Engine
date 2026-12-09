layout(set = 0, binding = 3, std140) uniform MaterialUniforms {
    float alphaCutoff;
    float roughness;
    float metallic;
    float padding;
    vec4 baseColorFactor;
    vec4 emission;
} material;
