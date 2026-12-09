#pragma once

#include "dd/vulkan/graphics_pipeline.h"

#include <memory>
#include <vector>
#include <map>

namespace dd_renderer {

struct GBuffer;
struct CameraBindings;
struct ShadowMap;
class Scene;

/// 读取当前帧的 GBuffer 和级联阴影，以一个全屏三角形完成方向光着色。
class LightingPass {
public:
    LightingPass(VkDevice device, std::uint32_t frameCount);
    ~LightingPass();
    LightingPass(const LightingPass&) = delete;
    LightingPass& operator=(const LightingPass&) = delete;

    void record(VkCommandBuffer commands, std::size_t frameIndex, VkImageView target, VkExtent2D extent,
                VkFormat colorFormat, const GBuffer& gbuffer, const CameraBindings& camera,
                const ShadowMap& shadow, const Scene& scene);

private:
    void releaseDescriptors() noexcept;
    VkDevice device_;
    VkDescriptorSetLayout gbufferLayout_{};
    VkDescriptorPool pool_{};
    std::vector<VkDescriptorSet> sets_;
    std::map<VkFormat, std::unique_ptr<dd_vulkan::GraphicsPipeline>> pipelines_;
};

} // namespace dd_renderer
