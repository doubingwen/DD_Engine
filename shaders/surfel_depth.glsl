// 每个圆盘对应图集中的一个 7×7 小块。方向编码和深度矩参考 W298/SurfelGI。
// Copyright (c) 2024 W298，MIT 许可见 third_party/SurfelGI/LICENSE。
#include "surfel_grid_config.h"

const int surfelDepthInterior = surfelDepthSide - 2;

// 追踪和查询必须使用同一组切线轴。局部 +Z 沿圆盘法线。
mat3 hemisphereBasis(vec3 N) {
    vec3 axis = abs(N.z) < 0.99 ? vec3(0, 0, 1) : vec3(0, 1, 0);
    vec3 T = normalize(cross(axis, N));
    return mat3(T, cross(N, T), N);
}

ivec2 depthTileOrigin(uint id, int atlasWidth) {
    uint columns = uint(atlasWidth / surfelDepthSide);
    return ivec2(id % columns, id / columns) * surfelDepthSide;
}

// 半八面体映射。法线方向在中心，切平面方向落到四条边。
vec2 depthTexel(vec3 localDir) {
    vec2 p = localDir.xy / max(abs(localDir.x) + abs(localDir.y) + max(localDir.z, 0.0), 1e-8);
    vec2 oct = vec2(p.x - p.y, p.x + p.y);
    // 内部格子的中心为 1 到 5，边界为 0.5 和 5.5。双线性过滤可以读到本盘的保护边。
    return 0.5 + clamp(oct * 0.5 + 0.5, 0.0, 1.0) * float(surfelDepthInterior);
}

// 单点查询和样本归类只选内部格子，保护边没有独立的历史。
ivec2 depthCell(vec3 localDir) {
    return clamp(ivec2(depthTexel(localDir) + 0.5), ivec2(1), ivec2(surfelDepthInterior));
}

// 距离超过该方向的平均深度时，按距离方差降低贡献。
float depthVisibility(vec4 depth, float dist) {
    if (depth.z <= 0.0 || dist <= depth.x) return 1.0;
    float variance = max(depth.y - depth.x * depth.x, 0.0);
    float excess = dist - depth.x;
    float visibility = variance / max(variance + excess * excess, 1e-10);
    // 刚采到一条很短的射线时，避免直接把整个方向判黑。
    return mix(1.0, visibility, smoothstep(0.0, 4.0, depth.z));
}

// 从提供光照的圆盘指向接收点。
float surfelVisibility(sampler2D atlas, uint id, vec3 normal, vec3 toReceiver) {
    float dist = length(toReceiver);
    if (dist < 1e-5) return 1.0;
    vec3 localDir = transpose(hemisphereBasis(normal)) * (toReceiver / dist);
    ivec2 size = textureSize(atlas, 0);
    vec2 origin = vec2(depthTileOrigin(id, size.x));
    vec2 uv = (origin + 0.5 + depthTexel(localDir)) / vec2(size);
    return depthVisibility(textureLod(atlas, uv, 0.0), dist);
}
