#version 450
#extension GL_EXT_samplerless_texture_functions : require

layout(location = 0) in vec2 uv;
layout(location = 1) in vec3 worldPosition;
layout(location = 2) in vec3 worldNormal;
layout(location = 3) in vec4 worldTangent;
layout(location = 4) in vec3 toCamera;
layout(location = 5) in float viewDepth;
layout(set = 0, binding = 0) uniform sampler2D baseColor;
layout(set = 0, binding = 1) uniform sampler2D normalMap;
layout(set = 0, binding = 2) uniform sampler2D ormMap;
layout(set = 2, binding = 0) uniform texture2DArray shadowDepth;
layout(set = 2, binding = 1, std140, column_major) uniform ShadowCascades {
    mat4 lightVP[4];
    vec4 splitDepths;
    vec4 blendStarts;
    vec4 texelDepthScales;
} shadows;
layout(location = 0) out vec4 outColor;

// 前 64 字节由顶点着色器的模型矩阵 M 使用。
layout(push_constant, std430) uniform DirectionalLightConstants {
    layout(offset = 64) vec3 direction;
    float intensity;
    vec3 color;
} light;

const float PI = 3.14159265;

vec3 mappedNormal(vec3 N, vec3 tangentNormal, vec3 dpdx, vec3 dpdy, vec2 duvdx, vec2 duvdy) {
    vec3 T = worldTangent.xyz;
    float handedness = worldTangent.w;
    if (handedness == 0.0) {
        // 未提供切线的网格从同一三角形的位置和 UV 导数重建。
        float det = duvdx.x * duvdy.y - duvdx.y * duvdy.x;
        if (abs(det) < 1e-12) return N;
        T = (dpdx * duvdy.y - dpdy * duvdx.y) / det;
        vec3 B = (dpdy * duvdx.x - dpdx * duvdy.x) / det;
        handedness = sign(dot(cross(N, T), B));
    }
    T -= N * dot(N, T);
    if (dot(T, T) < 1e-12) return N;
    T = normalize(T);
    return normalize(mat3(T, handedness * cross(N, T), N) * tangentNormal);
}

// 直接光的微表面 BRDF：GGX 分布、Smith 可见性和 Schlick 菲涅耳。
vec3 directBRDF(vec3 albedo, float roughness, float metallic, vec3 N, vec3 V, vec3 L) {
    vec3 H = normalize(V + L);
    float NoL = max(dot(N, L), 0.0);
    float NoV = max(dot(N, V), 0.0001);
    float NoH = clamp(dot(N, H), 0.0, 1.0);
    float VoH = clamp(dot(V, H), 0.0, 1.0);
    float alpha = roughness * roughness;
    float a2 = alpha * alpha;
    float d = (1.0 - NoH * NoH) + NoH * NoH * a2;
    float D = a2 / (PI * d * d);
    float smithV = NoL * sqrt(NoV * NoV * (1.0 - a2) + a2);
    float smithL = NoV * sqrt(NoL * NoL * (1.0 - a2) + a2);
    float visibility = 0.5 / max(smithV + smithL, 1e-6);
    vec3 F0 = mix(vec3(0.04), albedo, metallic);
    vec3 F = F0 + (1.0 - F0) * pow(1.0 - VoH, 5.0);
    vec3 diffuse = (1.0 - F) * (1.0 - metallic) * albedo / PI;
    return diffuse + D * visibility * F;
}

float cascadeVisibility(int layer, vec3 geometricNormal, vec3 L, vec3 dpdx, vec3 dpdy) {
    mat4 lightVP = shadows.lightVP[layer];
    // 光源使用正交投影，clip.w 恒为 1。先取世界坐标导数，避免跨级联求导。
    vec3 ndc = (lightVP * vec4(worldPosition, 1.0)).xyz;
    vec2 shadowUV = ndc.xy * 0.5 + 0.5;
    vec3 dx = mat3(lightVP) * dpdx * vec3(0.5, 0.5, 1.0);
    vec3 dy = mat3(lightVP) * dpdy * vec3(0.5, 0.5, 1.0);
    float det = dx.x * dy.y - dx.y * dy.x;
    vec2 depthGradient = abs(det) > 1e-12
        ? vec2(dx.z * dy.y - dy.z * dx.y, dx.x * dy.z - dy.x * dx.z) / det
        : vec2(0.0);
    if (any(lessThan(shadowUV, vec2(0))) || any(greaterThanEqual(shadowUV, vec2(1))) ||
        ndc.z < 0.0 || ndc.z > 1.0) return 1.0;

    // 每级用自己的 texel 深度尺度设置偏差，保留远处和近处的接触阴影。
    float depthScale = shadows.texelDepthScales[layer];
    float bias = max(2.0 / 65535.0, depthScale * mix(1.5, 0.35, clamp(dot(geometricNormal, L), 0.0, 1.0)));
    float gradientLimit = 16.0 * depthScale;
    ivec2 size = textureSize(shadowDepth, 0).xy;
    vec2 texel = shadowUV * vec2(size) - 0.5;
    ivec2 center = ivec2(floor(texel));
    vec2 fraction = fract(texel);
    // 对 3×3 PCF 比较结果做双线性插值，合并重复采样后最多读取 4×4 个 texel。
    vec4 weightsX = vec4(1.0 - fraction.x, 1.0, 1.0, fraction.x);
    vec4 weightsY = vec4(1.0 - fraction.y, 1.0, 1.0, fraction.y);
    float lit = 0.0;
    for (int y = -1; y <= 2; ++y) {
        for (int x = -1; x <= 2; ++x) {
            ivec2 pixel = center + ivec2(x, y);
            float visible = 1.0;
            if (all(greaterThanEqual(pixel, ivec2(0))) && all(lessThan(pixel, size))) {
                vec2 offsetUV = (vec2(pixel) + 0.5) / vec2(size) - shadowUV;
                float receiverDepth = ndc.z + clamp(dot(depthGradient, offsetUV), -gradientLimit, gradientLimit);
                visible = float(receiverDepth - bias <= texelFetch(shadowDepth, ivec3(pixel, layer), 0).r);
            }
            lit += visible * weightsX[x + 1] * weightsY[y + 1];
        }
    }
    return lit / 9.0;
}

float shadowVisibility(vec3 geometricNormal, vec3 L, vec3 dpdx, vec3 dpdy) {
    if (viewDepth >= shadows.splitDepths.w) return 1.0;
    int layer = int(viewDepth > shadows.splitDepths.x) + int(viewDepth > shadows.splitDepths.y)
              + int(viewDepth > shadows.splitDepths.z);
    float visibility = cascadeVisibility(layer, geometricNormal, L, dpdx, dpdy);
    if (viewDepth <= shadows.blendStarts[layer]) return visibility;

    float blend = smoothstep(shadows.blendStarts[layer], shadows.splitDepths[layer], viewDepth);
    float nextVisibility = layer < 3 ? cascadeVisibility(layer + 1, geometricNormal, L, dpdx, dpdy) : 1.0;
    return mix(visibility, nextVisibility, blend);
}

void main() {
    vec4 albedo = texture(baseColor, uv);
    vec3 tangentNormal = texture(normalMap, uv).rgb * 2.0 - 1.0;
    vec3 orm = texture(ormMap, uv).rgb;
    float roughness = clamp(orm.g, 0.045, 1.0);
    float metallic = orm.b;
    vec3 dpdx = dFdx(worldPosition), dpdy = dFdy(worldPosition);
    vec3 geometricNormal = normalize(dot(worldNormal, worldNormal) > 0.0 ? worldNormal : cross(dpdx, dpdy));
    vec3 N = mappedNormal(geometricNormal, tangentNormal, dpdx, dpdy, dFdx(uv), dFdy(uv));
    vec3 V = normalize(toCamera);
    if (dot(geometricNormal, V) < 0.0) {
        geometricNormal = -geometricNormal;
        N = -N;
    }
    vec3 L = -light.direction;
    float NoL = max(dot(N, L), 0.0);
    vec3 direct = vec3(0.0);
    if (NoL > 0.0 && dot(N, V) > 0.0) {
        vec3 radiance = light.color * light.intensity;
        float shadow = shadowVisibility(geometricNormal, L, dpdx, dpdy);
        direct = directBRDF(albedo.rgb, roughness, metallic, N, V, L)
               * radiance * NoL * shadow;
    }
    // ORM.r 用于间接光遮蔽；当前仅计算方向光的直接贡献。
    outColor = vec4(direct, albedo.a);
}
