#pragma once

#include <vulkan/vulkan.h>
#include <cstdint>
#include <span>
#include <vector>

namespace dd_renderer {
/// 用已创建的管线布局和嵌入的 SPIR-V 创建计算管线。调用方负责销毁管线。
VkPipeline createSurfelComputePipeline(VkDevice device, VkPipelineLayout layout, std::span<const uint32_t> code);

/// set 0 依次绑定存储缓冲，可在末尾加一个采样器和图像。set 1 使用当前帧的相机。
class SurfelComputeBindings {
public:
    SurfelComputeBindings(VkDevice device, VkPhysicalDevice physicalDevice, VkDescriptorSetLayout cameraLayout,
                          uint32_t frameCount, uint32_t bufferCount, uint32_t pushConstantBytes = 0,
                          bool hasSampledImage = false);
    ~SurfelComputeBindings();
    SurfelComputeBindings(const SurfelComputeBindings&) = delete;
    SurfelComputeBindings& operator=(const SurfelComputeBindings&) = delete;

    VkPipeline makePipeline(std::span<const uint32_t> code) const;
    [[nodiscard]] VkPipelineLayout layout() const noexcept { return layout_; }
    void bind(VkCommandBuffer commands, std::size_t frameIndex, VkDescriptorSet cameraSet,
              std::span<const VkBuffer> handles, const VkDescriptorImageInfo* sampledImage = nullptr);

private:
    void release() noexcept;
    VkDevice device_;
    VkDescriptorSetLayout setLayout_{};
    VkDescriptorPool descriptorPool_{};
    VkPipelineLayout layout_{};
    std::vector<VkDescriptorSet> sets_;
    std::vector<VkDescriptorBufferInfo> buffers_;
    std::vector<VkWriteDescriptorSet> writes_;
};

void surfelBarrier(VkCommandBuffer commands, VkPipelineStageFlags2 src, VkAccessFlags2 srcAccess,
                   VkPipelineStageFlags2 dst, VkAccessFlags2 dstAccess);

} // namespace dd_renderer
