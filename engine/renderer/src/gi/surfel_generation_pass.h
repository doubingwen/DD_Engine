#pragma once

#include <vulkan/vulkan.h>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace dd_renderer {

struct GBuffer;
class SurfelPool;

/// 从屏幕中心可见表面的深度与法线生成首个圆盘，写入场景的 Surfel 池。
class SurfelGenerationPass {
public:
    SurfelGenerationPass(VkDevice device, VkPhysicalDevice physicalDevice, VkDescriptorSetLayout cameraLayout,
                         std::uint32_t frameCount);
    ~SurfelGenerationPass();
    SurfelGenerationPass(const SurfelGenerationPass&) = delete;
    SurfelGenerationPass& operator=(const SurfelGenerationPass&) = delete;

    void record(VkCommandBuffer commands, std::size_t frameIndex, const GBuffer& gbuffer,
                VkDescriptorSet cameraSet, const SurfelPool& pool);

private:
    void release() noexcept;
    VkDevice device_;
    VkDescriptorSetLayout setLayout_{};
    VkDescriptorPool descriptorPool_{};
    VkPipelineLayout pipelineLayout_{};
    VkPipeline pipeline_{};
    std::vector<VkDescriptorSet> sets_;
};

} // namespace dd_renderer
