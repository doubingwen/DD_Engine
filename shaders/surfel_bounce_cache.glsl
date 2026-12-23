// 参考 W298/SurfelGI，在命中点查询附近圆盘已经积累的间接光。
// Copyright (c) 2024 W298，MIT 许可见 third_party/SurfelGI/LICENSE。
#include "camera.glsl"
#include "surfel_grid.glsl"

layout(set = 0, binding = 9, rgba16f) uniform image2DArray depthAtlas;
layout(set = 0, binding = 10, std430) readonly buffer Grid {
    uint referenceCount;
    uint overflowCellCount;
    CellInfo cells[];
};
layout(set = 0, binding = 11, std430) readonly buffer References { uint cellToSurfel[]; };
#ifdef DD_SURFEL_SLEEPING
layout(set = 0, binding = 13, std430) buffer Requests {
    SleepingRequestHeader header;
    SleepingRequest requests[];
};

// 先在命中点所在格子排队，再把通过的请求连续写到列表中。不同格子不再争用同一个哈希槽。
void requestSleepingSurfel(uint cellIndex, vec3 position, vec3 normal) {
    // atomicAdd 返回加一前的值。前 8 次得到 0～7，后面的请求不写入列表。
    uint reserved = atomicAdd(header.reservations[cellIndex], 1u);
    if (reserved >= sleepingPerCellLimit) return;

    // 只受圆盘池的物理容量约束。最终可用的空位由屏幕补点完成后的 Generate 决定。
    uint slot = atomicAdd(header.requestCount, 1u);
    if (slot >= requests.length()) {
        atomicAdd(header.requestCount, -1u);
        return;
    }
    requests[slot] = SleepingRequest(position, cellIndex, normal);
}
#endif

// 命中点缺少可信样本就返回 false，由调用方决定是否继续追踪。黑色本身是有效光照。
bool lookupBounceHistory(uint sourceID, vec3 position, vec3 normal, out vec3 light) {
    const uint minimumHistory = 4u;
    if (traceFrame < minimumHistory) return false;
    uint cellIndex = surfelGridIndex(surfelGridCell(position, eye.xyz));
    if (cellIndex == invalidSurfelCell) return false;
    CellInfo cell = cells[cellIndex];
    // 引用表溢出时该格也显示为 0 项，但并不缺盘，不能继续向它补点。
    if (cell.offset >= uint(cellToSurfel.length())) return false;
    // W298 的密集格子直接跳过缓存查询，不申请新盘。正好 64 个时仍检查全部候选。
    if (cell.count > 64u) return false;
    // 格子已有引用数和本帧的预留数是两项独立判断。已有同面覆盖时等待它收敛。
    bool needsSurfel = cell.count < 8u;

    uint previous = 1u - traceFrame % 2u;
    vec3 sum = vec3(0.0);
    float weightSum = 0.0;
    for (uint i = 0u; i < cell.count; ++i) {
        uint id = cellToSurfel[cell.offset + i];
        vec3 delta = position - surfels[id].position;
        float radius = surfels[id].radius;
        float dist2 = dot(delta, delta);
        if (dist2 >= radius * radius) continue;
        vec3 N = surfels[id].normal;
        float alignment = dot(normal, N);
        float height = abs(dot(delta, N)) / radius;
        if (alignment <= 0.9 || height >= 0.1) continue;
        needsSurfel = false;
        if (id == sourceID || historyLength(id) < minimumHistory) continue;

        // 只用上一帧同一圆盘的方向深度。没有采到该方向或半径变化过大时继续找。
        float dist = sqrt(dist2);
        float visibility = 1.0;
        if (dist > 1e-5) {
            vec3 localDir = transpose(hemisphereBasis(N)) * (delta / dist);
            ivec2 tile = depthTileOrigin(id, imageSize(depthAtlas).x);
            ivec2 pixel = tile + depthCell(localDir);
            vec4 depth = imageLoad(depthAtlas, ivec3(pixel, previous));
            // 引导后的单个样本权重可以小于 1。零才表示这个方向还没有深度。
            if (depth.z <= 0.0 || radius > depth.w || radius < 0.5 * depth.w) continue;
            visibility = depthVisibility(depth, dist);
            if (visibility < 0.5) continue;
        }
        float weight = smoothstep(0.9, 1.0, alignment) * (1.0 - smoothstep(0.0, 0.1, height))
                     * (1.0 - smoothstep(0.0, radius, dist)) * visibility;
        // Ray 只读取这一字段，后面的 Integrate 才写入本帧的长期均值。
        sum += weight * surfels[id].indirectDiffuse;
        weightSum += weight;
        if ((recycleInfo[id].status & surfelSleeping) != 0u && weight > 0.0)
            atomicAdd(recycleInfo[id].cacheReferences, 1u);
    }
    if (weightSum < 0.1) {
#ifdef DD_SURFEL_SLEEPING
        if (needsSurfel) requestSleepingSurfel(cellIndex, position, normal);
#endif
        return false;
    }
    light = sum / weightSum;
    return true;
}
