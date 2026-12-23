#pragma once

#include "dd/vulkan/device_local_buffer.h"
#include "surfel_compute_bindings.h"
#include <cstddef>
#include <cstdint>

namespace dd_renderer {
class SurfelPool;

/// 建表结果。两个缓冲由建表 Pass 持有，后续 Pass 只借用句柄。
struct SurfelGrid {
    VkBuffer cellInfo;
    VkBuffer cellToSurfel;
};

/// 每帧从已有圆盘重建以相机为中心的空间网格。
class SurfelGridBuildPass {
public:
    SurfelGridBuildPass(VkDevice device, VkPhysicalDevice physicalDevice,
                        VkDescriptorSetLayout cameraLayout, std::uint32_t frameCount);
    ~SurfelGridBuildPass();
    SurfelGridBuildPass(const SurfelGridBuildPass&) = delete;
    SurfelGridBuildPass& operator=(const SurfelGridBuildPass&) = delete;

    SurfelGrid record(VkCommandBuffer commands, std::size_t frameIndex, VkDescriptorSet cameraSet, const SurfelPool& pool);
    // 网格每帧重建内容，两个缓冲的句柄在创建时就已确定，Ray 可以提前绑定。
    [[nodiscard]] SurfelGrid grid() const noexcept { return {cellInfo.handle(), cellToSurfel.handle()}; }

    /// 前两个 uint 分别是有效引用总数和容量不足跳过的格子数，随后每格保存 {offset, count}。
    const dd_vulkan::DeviceLocalBuffer cellInfo;
    /// 每格的圆盘 ID 连续存放在 [offset, offset + count) 内，count 为零时无需读取。
    //整个场景的surfel都在cellToSurfel中
    const dd_vulkan::DeviceLocalBuffer cellToSurfel;

private:
    void release() noexcept;
    VkDevice device_;
    SurfelComputeBindings bindings_;
    VkPipeline prepareGrid_{}, count_{}, allocate_{}, fill_{};
};
} // namespace dd_renderer
