#pragma once

#include "dd/vulkan/graphics_pipeline.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace dd_renderer {

struct CameraBindings;
struct SurfaceBindings;
class SurfelPool;
enum class SurfelView;

/// V/R 按圆盘实例绘制，G/B 用全屏三角形显示插值后的可见度或反弹光。
class SurfelVisualizationPass {
public:
    SurfelVisualizationPass(VkDevice device, std::uint32_t frameCount);
    ~SurfelVisualizationPass();
    SurfelVisualizationPass(const SurfelVisualizationPass&) = delete;
    SurfelVisualizationPass& operator=(const SurfelVisualizationPass&) = delete;

    void record(VkCommandBuffer commands, std::size_t frameIndex, VkImageView target, VkFormat colorFormat,
                const SurfaceBindings& surface, const CameraBindings& camera, const SurfelPool& pool, SurfelView view,
                VkImageView gatheredMap = VK_NULL_HANDLE);

private:
    void releaseDescriptors() noexcept;
    VkDevice device_;
    VkDescriptorSetLayout setLayout_{};
    VkDescriptorPool descriptorPool_{};
    std::vector<VkDescriptorSet> sets_;
    std::unique_ptr<dd_vulkan::GraphicsPipeline> discPipeline_;
    std::unique_ptr<dd_vulkan::GraphicsPipeline> gatherPipeline_;
};

} // namespace dd_renderer
