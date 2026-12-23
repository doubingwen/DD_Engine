#ifndef DD_SURFEL_RAY_BUDGET_H
#define DD_SURFEL_RAY_BUDGET_H

// 每盘由 8 个线程合作，超过 8 条的路径分轮追踪。
const int surfelRayTeamSize = 8;
// 引导图在余弦采样的 (u,v) 方形中分格。每格占一个 uint，按圆盘 ID 连续存放。
const int surfelGuideSide = 4;
const int surfelGuideCells = surfelGuideSide * surfelGuideSide;

#ifndef __cplusplus
// W298 默认每个普通盘 16～64 条，休眠盘 1～4 条。只计主路径，不含反弹和阴影射线。
const uint maxPathsPerSurfel = 64u;
const uint maxPathsPerSleepingSurfel = 4u;
#endif

#endif
