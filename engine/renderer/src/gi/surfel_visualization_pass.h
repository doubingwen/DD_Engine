#pragma once

#include "dd/vulkan/graphics_pipeline.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace dd_renderer {

struct CameraBindings;
struct GBuffer;
class SurfelPool;

/// 只读圆盘池和相机深度，将存活圆盘按实际位置、朝向和半径绘制到交换链。
class SurfelVisualizationPass {
public:
    SurfelVisualizationPass(VkDevice device, std::uint32_t frameCount);
    ~SurfelVisualizationPass();
    SurfelVisualizationPass(const SurfelVisualizationPass&) = delete;
    SurfelVisualizationPass& operator=(const SurfelVisualizationPass&) = delete;

    void record(VkCommandBuffer commands, std::size_t frameIndex, VkImageView target, VkFormat colorFormat,
                const GBuffer& gbuffer, const CameraBindings& camera, const SurfelPool& pool);

private:
    void releaseDescriptors() noexcept;
    VkDevice device_;
    VkDescriptorSetLayout setLayout_{};
    VkDescriptorPool descriptorPool_{};
    std::vector<VkDescriptorSet> sets_;
    std::unique_ptr<dd_vulkan::GraphicsPipeline> pipeline_;
};

} // namespace dd_renderer
