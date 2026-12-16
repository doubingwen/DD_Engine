#pragma once

#include "dd/vulkan/device.h"
#include "dd/vulkan/device_local_buffer.h"

#include <array>
#include <cstdint>

namespace dd_renderer {

/// 与 surfel.glsl 对齐。几何和天空可见度占前 32 字节，末尾一组保存 RGB 反弹光。
struct alignas(16) Surfel {
    std::array<float, 3> position{};
    float radius{};
    std::array<float, 3> normal{};
    float skyVisibility{}; // 余弦加权半球中未被场景遮挡的比例，R 和 G 视图共用。
    std::array<float, 3> indirectDiffuse{}; // 主画面与 B 共用的多跳漫反射（辐照度 / π），尚未乘接收面颜色。
};
static_assert(offsetof(Surfel, indirectDiffuse) == 32 && sizeof(Surfel) == 48);

/// 和圆盘共用同一槽位下标，独立记录剩余寿命、已存活帧数和状态位。
struct SurfelRecycleInfo {
    std::uint32_t life{};
    std::uint32_t frame{};
    std::uint32_t status{};
    std::uint32_t lastSeenFrame{};
};
static_assert(sizeof(SurfelRecycleInfo) == 16);

/// 由 Scene 持有的跨帧 GPU 池。alive 和 dead 存槽位编号，圆盘本体按编号访问。
class SurfelPool {
public:
    static constexpr std::uint32_t capacity = 150'000;

    SurfelPool(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice);

    /// 存一个 uint32_t，表示当前活跃圆盘数，初始为 0。遍历 alive 时以这个数量为上限。
    const dd_vulkan::DeviceLocalBuffer aliveCount;
    /// 按槽位编号存储圆盘几何数据。surfels[id] 包含圆心的世界坐标、半径和法线。
    const dd_vulkan::DeviceLocalBuffer surfels;
    /// 活跃槽位编号表。遍历到第 i 项时，先取 id = alive[i]，再用 id 访问圆盘及其回收信息。
    const dd_vulkan::DeviceLocalBuffer alive;
    /// 空闲栈。更新或生成结束时，前 capacity - aliveCount 项有效，尾部取出和归还 ID。
    const dd_vulkan::DeviceLocalBuffer dead;
    /// 按槽位编号存储生命周期数据。recycleInfo[id] 记录同一个圆盘的剩余寿命、已存活帧数和状态。
    const dd_vulkan::DeviceLocalBuffer recycleInfo;
};

} // namespace dd_renderer
