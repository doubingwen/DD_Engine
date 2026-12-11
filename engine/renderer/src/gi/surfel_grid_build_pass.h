#pragma once

#include "dd/vulkan/device_local_buffer.h"
#include <cstddef>
#include <cstdint>
#include <vector>

namespace dd_renderer {
class SurfelPool;

/// 每帧从已有圆盘重建相机相对网格。cellInfo 的首个 uint 为引用总数，其后每格为 {offset, count}。
class SurfelGridBuildPass {
public:
    SurfelGridBuildPass(VkDevice device, VkPhysicalDevice physicalDevice,
                        VkDescriptorSetLayout cameraLayout, std::uint32_t frameCount);
    ~SurfelGridBuildPass();
    SurfelGridBuildPass(const SurfelGridBuildPass&) = delete;
    SurfelGridBuildPass& operator=(const SurfelGridBuildPass&) = delete;

    void record(VkCommandBuffer commands, std::size_t frameIndex, VkDescriptorSet cameraSet, const SurfelPool& pool);
    const dd_vulkan::DeviceLocalBuffer cellInfo;
    const dd_vulkan::DeviceLocalBuffer cellToSurfel;

private:
    void release() noexcept;
    VkDevice device_;
    VkDescriptorSetLayout setLayout_{};
    VkDescriptorPool descriptorPool_{};
    VkPipelineLayout layout_{};
    VkPipeline count_{}, allocate_{}, fill_{};
    std::vector<VkDescriptorSet> sets_;
};
} // namespace dd_renderer
