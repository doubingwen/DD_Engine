#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_samplerless_texture_functions : require
#ifdef DD_LOCAL_SHADOWS
#extension GL_EXT_ray_query : require
#endif

#include "camera.glsl"
#include "surface_lighting.glsl"
#include "mapped_normal.glsl"
#include "material_alpha.glsl"

layout(location = 0) in vec2 uv;
layout(location = 1) in vec3 worldPosition;
layout(location = 2) in vec3 worldNormal;
layout(location = 3) in vec4 worldTangent;
layout(location = 4) in vec3 toCamera;

layout(set = 0, binding = 0) uniform sampler2D baseColor;
layout(set = 0, binding = 1) uniform sampler2D normalMap;
layout(set = 0, binding = 2) uniform sampler2D ormMap;
layout(set = 0, binding = 4) uniform sampler2D emissiveMap;

layout(location = 0) out vec4 color;

void main() {
    vec4 albedo = texture(baseColor, uv) * material.baseColorFactor;
    vec3 tangentNormal = texture(normalMap, uv).rgb * 2.0 - 1.0;
    vec3 orm = texture(ormMap, uv).rgb * vec3(1.0, material.roughness, material.metallic);
    vec3 dpdx = dFdx(worldPosition), dpdy = dFdy(worldPosition);
    vec3 geometricNormal = normalize(dot(worldNormal, worldNormal) > 0.0 ? worldNormal : cross(dpdx, dpdy));
    vec3 N = mappedNormal(geometricNormal, worldTangent, tangentNormal, dpdx, dpdy, dFdx(uv), dFdy(uv));
    if (dot(geometricNormal, toCamera) < 0.0) {
        geometricNormal = -geometricNormal;
        N = -N;
    }

    // Surfel 图对应玻璃背后的不透明表面，背景中的间接光由 Alpha 混合保留。
    vec3 lit = directLighting(albedo.rgb, clamp(orm.g, 0.045, 1.0), orm.b,
                              N, geometricNormal, worldPosition, dpdx, dpdy);
    vec3 emission = texture(emissiveMap, uv).rgb * material.emission.rgb;
    color = vec4(lit + emission, albedo.a);
}
