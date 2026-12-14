#pragma once

#include <vulkan/vulkan.h>
#include <cstdint>
#include <span>
#include <vector>

namespace dd_renderer {
//SurfelGridBuildPass , SurfelUpdatePass用的bingdingset一样
/// 更新和建表共用。set 0 依次绑定存储缓冲，set 1 使用当前帧的相机。
class SurfelComputeBindings {
public:
    SurfelComputeBindings(VkDevice device, VkPhysicalDevice physicalDevice, VkDescriptorSetLayout cameraLayout,
                          uint32_t frameCount, uint32_t bufferCount);
    ~SurfelComputeBindings();
    SurfelComputeBindings(const SurfelComputeBindings&) = delete;
    SurfelComputeBindings& operator=(const SurfelComputeBindings&) = delete;

    VkPipeline makePipeline(std::span<const uint32_t> code) const;
    void bind(VkCommandBuffer commands, std::size_t frameIndex, VkDescriptorSet cameraSet,
              std::span<const VkBuffer> handles);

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
