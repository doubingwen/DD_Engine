#pragma once

#include "dd/vulkan/image.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace dd_renderer {

struct GBuffer;
struct SurfelGrid;
class SurfelPool;

/// 查询已有圆盘的覆盖度，每个工作组在覆盖度最低的可见表面尝试补一个圆盘。
class SurfelGenerationPass {
public:
    SurfelGenerationPass(VkDevice device, VkPhysicalDevice physicalDevice, VkDescriptorSetLayout cameraLayout,
                         std::uint32_t frameCount);
    ~SurfelGenerationPass();
    SurfelGenerationPass(const SurfelGenerationPass&) = delete;
    SurfelGenerationPass& operator=(const SurfelGenerationPass&) = delete;

    /// 返回当前帧槽的半分辨率 R32F 覆盖度图，布局为 GENERAL。
    const dd_vulkan::Image& record(VkCommandBuffer commands, std::size_t frameIndex, const GBuffer& gbuffer,
                                   VkDescriptorSet cameraSet, const SurfelPool& pool, const SurfelGrid& grid);

private:
    void release() noexcept;
    VkDevice device_;
    VkPhysicalDevice physicalDevice_;
    VkDescriptorSetLayout setLayout_{};
    VkDescriptorPool descriptorPool_{};
    VkPipelineLayout pipelineLayout_{};
    VkPipeline pipeline_{};
    std::uint32_t generationFrame_ = 0; // 每次生成递增，独立于循环使用的帧槽编号。
    std::vector<VkDescriptorSet> sets_;
    std::vector<std::unique_ptr<dd_vulkan::Image>> coverageMaps_;
};

} // namespace dd_renderer
