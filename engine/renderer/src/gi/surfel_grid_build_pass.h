#pragma once

#include "dd/vulkan/device_local_buffer.h"
#include <cstddef>
#include <cstdint>
#include <vector>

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

    /// 前两个 uint 分别是有效引用总数和容量不足跳过的格子数，随后每格保存 {offset, count}。
    const dd_vulkan::DeviceLocalBuffer cellInfo;
    /// 每格的圆盘 ID 连续存放在 [offset, offset + count) 内，count 为零时无需读取。
    //整个场景的surfel都在cellToSurfel中
    const dd_vulkan::DeviceLocalBuffer cellToSurfel;

private:
    void release() noexcept;
    VkDevice device_;
    VkDescriptorSetLayout setLayout_{};
    VkDescriptorPool descriptorPool_{};
    VkPipelineLayout layout_{};
    VkPipeline prepare_{}, count_{}, allocate_{}, fill_{};
    std::vector<VkDescriptorSet> sets_;
};
} // namespace dd_renderer
