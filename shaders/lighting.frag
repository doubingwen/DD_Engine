#version 460
#extension GL_EXT_samplerless_texture_functions : require
#extension GL_GOOGLE_include_directive : require
#ifdef DD_LOCAL_SHADOWS
#extension GL_EXT_ray_query : require
#endif

#include "camera.glsl"
#include "gbuffer_read.glsl"
#define ENVIRONMENT_SET 3
#include "environment.glsl"

layout(set = 0, binding = 0) uniform texture2D albedoMetallic;
layout(set = 0, binding = 1) uniform texture2D worldNormals;
layout(set = 0, binding = 2) uniform texture2D roughnessOcclusion;
layout(set = 0, binding = 3) uniform texture2D emissive;
layout(set = 0, binding = 4) uniform texture2D cameraDepth;
#ifdef DD_SURFEL_BOUNCE
layout(set = 0, binding = 5) uniform texture2D gatheredMap;
#include "surfel_upsample.glsl"
#endif
#include "surface_lighting.glsl"

layout(location = 0) out vec4 outColor;

void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    float depth = texelFetch(cameraDepth, pixel, 0).r;
    vec2 uv = gl_FragCoord.xy / vec2(textureSize(cameraDepth, 0));
    vec3 worldPosition = reconstructWorldPosition(uv, depth);
    vec3 dpdx = dFdx(worldPosition), dpdy = dFdy(worldPosition);
    if (depth >= 1.0) {
        // 天空没有运动向量，TAA 不会对它累积。用无抖动的逆 VP 还原观察方向，抵消相机平移。
        vec4 farPoint = inverseVP * vec4(uv * 2.0 - 1.0, 1.0, 1.0);
        vec3 direction = farPoint.xyz - eye.xyz * farPoint.w;
        vec3 sky = light.environmentIntensity > 0.0 ? sampleEnvironment(direction, light.environmentIntensity)
                                                   : vec3(0.018, 0.08, 0.28);
        outColor = vec4(sky, 1.0);
        return;
    }

    vec4 albedo = texelFetch(albedoMetallic, pixel, 0);
    float metallic = albedo.a;
    vec4 normals = texelFetch(worldNormals, pixel, 0);
    vec3 N = decodeNormal(normals.rg);
    vec3 geometricNormal = decodeNormal(normals.ba);
    vec2 surface = texelFetch(roughnessOcclusion, pixel, 0).rg;
    float roughness = max(surface.r, 0.045);
    vec3 direct = directLighting(albedo.rgb, roughness, metallic, N, geometricNormal, worldPosition, dpdx, dpdy);
    vec3 indirect = vec3(0.0);
#ifdef DD_SURFEL_BOUNCE
    // 圆盘已经保存了辐照度 / π。无样本时不补光，AO 只调节间接漫反射。
    vec3 bounce = upsampleLighting(pixel, worldPosition, geometricNormal);
    indirect = max(bounce, vec3(0.0)) * albedo.rgb * (1.0 - metallic) * surface.g;
#endif
    outColor = vec4(direct + indirect + texelFetch(emissive, pixel, 0).rgb, 1.0);
}
