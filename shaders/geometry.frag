#version 450
#extension GL_GOOGLE_include_directive : require

#include "mapped_normal.glsl"
#include "material_alpha.glsl"

layout(location = 0) in vec2 uv;
layout(location = 1) in vec3 worldPosition;
layout(location = 2) in vec3 worldNormal;
layout(location = 3) in vec4 worldTangent;
layout(location = 4) in vec3 toCamera;

layout(location = 6) in vec4 currentClip;
layout(location = 7) in vec4 previousClip;

layout(set = 0, binding = 0) uniform sampler2D baseColor;
layout(set = 0, binding = 1) uniform sampler2D normalMap;
layout(set = 0, binding = 2) uniform sampler2D ormMap;
layout(set = 0, binding = 4) uniform sampler2D emissiveMap;

layout(location = 0) out vec4 albedoMetallic;
layout(location = 1) out vec4 worldNormals;
layout(location = 2) out vec2 roughnessOcclusion;
layout(location = 3) out vec4 emissive;

// 单位向量投影到八面体，再将下半球折叠进 [-1, 1]² 的四角。
vec2 encodeNormal(vec3 n) {
    vec2 xy = n.xy / (abs(n.x) + abs(n.y) + abs(n.z));
    if (n.z < 0.0) {
        vec2 quadrant = mix(vec2(-1.0), vec2(1.0), greaterThanEqual(xy, vec2(0.0)));
        xy = (1.0 - abs(xy.yx)) * quadrant;
    }
    return xy;
}

layout(location = 4) out vec4 motion;

void main() {
    vec4 albedo = texture(baseColor, uv) * material.baseColorFactor;
    vec3 tangentNormal = texture(normalMap, uv).rgb * 2.0 - 1.0;
    vec3 orm = texture(ormMap, uv).rgb * vec3(1.0, material.roughness, material.metallic);
    vec3 dpdx = dFdx(worldPosition), dpdy = dFdy(worldPosition);
    vec3 geometricNormal = normalize(dot(worldNormal, worldNormal) > 0.0 ? worldNormal : cross(dpdx, dpdy));
    vec3 N = mappedNormal(geometricNormal, worldTangent, tangentNormal, dpdx, dpdy, dFdx(uv), dFdy(uv));
    if (albedo.a < material.alphaCutoff) discard;
    if (dot(geometricNormal, toCamera) < 0.0) {
        geometricNormal = -geometricNormal;
        N = -N;
    }

    // 正方向为上一帧到本帧的 UV 位移。新物体或上一帧在相机后方时放弃历史。
    motion = vec4(0.0, 0.0, 0.0, currentClip.w);
    if (previousClip.w > 0.0 && previousClip.z >= 0.0 && previousClip.z <= previousClip.w) {
        motion.xy = 0.5 * (currentClip.xy / currentClip.w - previousClip.xy / previousClip.w);
        motion.z = previousClip.w;
    }
    albedoMetallic = vec4(albedo.rgb, orm.b);
    worldNormals = vec4(encodeNormal(N), encodeNormal(geometricNormal));
    roughnessOcclusion = vec2(clamp(orm.g, 0.045, 1.0), orm.r);
    emissive = vec4(texture(emissiveMap, uv).rgb * material.emission.rgb, 0.0);
}
