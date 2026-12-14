// 建表使用的描述集。每格通过 offset 和 count 引用连续的 Surfel ID。
#include "surfel.glsl"
layout(set = 0, binding = 0, std430) readonly buffer ActiveCount { uint aliveCount; };
layout(set = 0, binding = 1, std430) readonly buffer ActiveList { uint alive[]; };
layout(set = 0, binding = 2, std430) readonly buffer Geometry { Surfel surfels[]; };
layout(set = 0, binding = 3, std430) buffer Grid {
    uint referenceCount; // 成功分配的 ID 项数。group通过这个来给每个group之间确定offset
    uint overflowCellCount; // 本帧因剩余容量不足而跳过的格子数。
    CellInfo cells[];
};
layout(set = 0, binding = 4, std430) writeonly buffer References { uint cellToSurfel[]; };
