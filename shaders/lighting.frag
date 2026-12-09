#version 450
#extension GL_EXT_samplerless_texture_functions : require
#extension GL_GOOGLE_include_directive : require

#include "camera.glsl"

layout(set = 0, binding = 0) uniform texture2D albedoMetallic;
layout(set = 0, binding = 1) uniform texture2D worldNormals;
layout(set = 0, binding = 2) uniform texture2D roughnessOcclusion;
layout(set = 0, binding = 3) uniform texture2D emissive;
layout(set = 0, binding = 4) uniform texture2D cameraDepth;
#include "surface_lighting.glsl"

layout(location = 0) out vec4 outColor;

// 还原 GeometryPass 存储的八面体编码单位法线。
vec3 decodeNormal(vec2 xy) {
    vec3 n = vec3(xy, 1.0 - abs(xy.x) - abs(xy.y));
    if (n.z < 0.0) {
        vec2 quadrant = mix(vec2(-1.0), vec2(1.0), greaterThanEqual(xy, vec2(0.0)));
        n.xy = (1.0 - abs(xy.yx)) * quadrant;
    }
    return normalize(n);
}

void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    float depth = texelFetch(cameraDepth, pixel, 0).r;
    vec2 uv = gl_FragCoord.xy / vec2(textureSize(cameraDepth, 0));
    // Vulkan 的 NDC 深度已经在 [0,1]，投影矩阵已处理 Y 方向。
    vec4 world = inverseVP * vec4(uv * 2.0 - 1.0 - jitter.xy, depth, 1.0);
    vec3 worldPosition = world.xyz / world.w;
    vec3 dpdx = dFdx(worldPosition), dpdy = dFdy(worldPosition);
    if (depth >= 1.0) {
        outColor = vec4(0.018, 0.08, 0.28, 1.0);
        return;
    }

    vec4 albedo = texelFetch(albedoMetallic, pixel, 0);
    float metallic = albedo.a;
    vec4 normals = texelFetch(worldNormals, pixel, 0);
    vec3 N = decodeNormal(normals.rg);
    vec3 geometricNormal = decodeNormal(normals.ba);
    vec2 surface = texelFetch(roughnessOcclusion, pixel, 0).rg;
    float roughness = max(surface.r, 0.045);
    float occlusion = surface.g;
    vec3 lit = shadeSurface(albedo.rgb, roughness, metallic, occlusion, N, geometricNormal, worldPosition, dpdx, dpdy);
    outColor = vec4(lit + texelFetch(emissive, pixel, 0).rgb, 1.0);
}
