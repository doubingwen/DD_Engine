#ifndef DD_SURFEL_GRID_CONFIG_H
#define DD_SURFEL_GRID_CONFIG_H

// C++ 和 GLSL 共用。CPU 分配的格子数量和 dispatch 大小必须与计算着色器一致。
const int surfelGridResolution = 64; // 中心立方体每轴的格数，也是外区每层沿 U、V 各自的格数。
const int surfelGridLayers = 16;     // 沿六个面向外各划分 16 层。
// 中心立方体有 resolution 层，六个外区各有 layers 层，每层均为 resolution² 个格子。
const int surfelGridCellCount = surfelGridResolution * surfelGridResolution *
                                (surfelGridResolution + 6 * surfelGridLayers);
const int surfelGridGroupSize = 64;  // 每个工作组的线程数，与空间划分的分辨率相互独立。
const int surfelCoverageGroupSize = 16; // Coverage 在屏幕上按 16×16 个采样点分组。
const int surfelDepthSide = 7; // 每盘 5×5 个半球方向，四边各留一行或一列保护边。
const int sleepingPerCellLimit = 8; // 每个格子每帧最多接受的休眠补点请求数。
// 每格一个 uint，另有一个全局请求计数。后面的 SleepingRequest 数组按 std430 对齐到 16 字节。
const int sleepingRequestHeaderBytes = ((surfelGridCellCount + 1) * 4 + 15) / 16 * 16;

#ifndef __cplusplus
struct SleepingRequestHeader {
    uint reservations[surfelGridCellCount];
    uint requestCount;
};
#endif

#endif
