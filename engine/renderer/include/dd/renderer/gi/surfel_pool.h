#pragma once

#include "dd/vulkan/device.h"
#include "dd/vulkan/device_local_buffer.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace dd_renderer {

/// 每个圆盘的 MSME 统计量。长期均值保存在 Surfel::indirectDiffuse，供其他 Pass 读取。
struct alignas(16) MsmeHistory {
    std::array<float, 3> shortMean{}; // 短期平均光照
    float vbbr{};                     // 根据噪声调节跟随速度的系数
    std::array<float, 3> variance{};  // RGB 各通道的方差
    float inconsistency{};            // 长短期均值差异的平滑估计
};
static_assert(offsetof(MsmeHistory, vbbr) == 12 && offsetof(MsmeHistory, variance) == 16);
static_assert(offsetof(MsmeHistory, inconsistency) == 28 && sizeof(MsmeHistory) == 32);

/// 与 surfel.glsl 的 std430 布局一致。一个槽位同时保存圆盘的几何、光照和滤波历史。
struct alignas(16) Surfel {
    std::array<float, 3> position{};
    float radius{};
    std::array<float, 3> normal{};
    float skyVisibility{}; // 余弦加权半球中未被场景遮挡的比例，R 和 G 视图共用。
    std::array<float, 3> indirectDiffuse{}; // 主画面与 B 共用的多跳漫反射（辐照度 / π），尚未乘接收面颜色。
    std::uint32_t nextDiffuseSample{}; // 下一条漫反射路径的 R2 序号。每个圆盘按自己的实际采样数推进。
    MsmeHistory msmeHistory{};
};
static_assert(offsetof(Surfel, indirectDiffuse) == 32 && offsetof(Surfel, nextDiffuseSample) == 44);
static_assert(offsetof(Surfel, msmeHistory) == 48 && sizeof(Surfel) == 80);

/// 和圆盘共用同一槽位下标，独立记录剩余寿命、已存活帧数和状态位。
struct SurfelRecycleInfo {
    std::uint32_t life{};
    std::uint32_t frame{};
    std::uint32_t status{}; // 0x01 休眠，0x02 被看到，0x04 继承，0x08 过密。
    std::uint32_t lastSeenFrame{};
    std::uint32_t cacheReferences{}; // 上一轮追踪对休眠圆盘的引用数，供 Update 决定是否续命。
};
static_assert(offsetof(SurfelRecycleInfo, cacheReferences) == 16 && sizeof(SurfelRecycleInfo) == 20);

/// 由 Scene 持有的跨帧 GPU 池。alive 和 dead 存槽位编号，圆盘本体按编号访问。
class SurfelPool {
public:
    static constexpr std::uint32_t capacity = 150'000;

    SurfelPool(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice);

    /// 存一个 uint32_t，表示当前活跃圆盘数，初始为 0。遍历 alive 时以这个数量为上限。
    const dd_vulkan::DeviceLocalBuffer aliveCount;
    /// 按槽位编号存储圆盘。复用 id 时，Generate 会连同光照和 MSME 历史一起初始化。
    const dd_vulkan::DeviceLocalBuffer surfels;
    /// 活跃槽位编号表。遍历到第 i 项时，先取 id = alive[i]，再用 id 访问圆盘及其回收信息。
    const dd_vulkan::DeviceLocalBuffer alive;
    /// 空闲栈。更新或生成结束时，前 capacity - aliveCount 项有效，尾部取出和归还 ID。
    const dd_vulkan::DeviceLocalBuffer dead;
    /// 按槽位编号存储生命周期数据。recycleInfo[id] 记录同一个圆盘的剩余寿命、已存活帧数和状态。
    const dd_vulkan::DeviceLocalBuffer recycleInfo;
};

} // namespace dd_renderer
