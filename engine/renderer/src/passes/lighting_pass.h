#pragma once

#include "dd/vulkan/graphics_pipeline.h"

#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace dd_renderer {

struct GBuffer;
struct CameraBindings;
struct ShadowMap;
class Scene;

/// 读取 GBuffer、级联阴影和可选的 Surfel 光照图，合成直接光与间接漫反射。
class LightingPass {
public:
    LightingPass(VkDevice device, std::uint32_t frameCount);
    ~LightingPass();
    LightingPass(const LightingPass&) = delete;
    LightingPass& operator=(const LightingPass&) = delete;

    void record(VkCommandBuffer commands, std::size_t frameIndex, VkImageView target, VkExtent2D extent,
                VkFormat colorFormat, const GBuffer& gbuffer, const CameraBindings& camera,
                const ShadowMap& shadow, const Scene& scene, VkImageView indirectDiffuse = VK_NULL_HANDLE);

private:
    void releaseDescriptors() noexcept;
    VkDevice device_;
    VkDescriptorSetLayout gbufferLayout_{};
    VkDescriptorPool pool_{};
    std::vector<VkDescriptorSet> sets_;
    // 按目标格式和是否采样间接光区分管线。
    std::map<std::pair<VkFormat, bool>, std::unique_ptr<dd_vulkan::GraphicsPipeline>> pipelines_;
};

} // namespace dd_renderer
