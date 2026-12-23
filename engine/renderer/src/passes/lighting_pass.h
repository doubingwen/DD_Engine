#pragma once

#include "dd/vulkan/graphics_pipeline.h"

#include <map>
#include <memory>
#include <tuple>
#include <vector>

namespace dd_renderer {

struct GBuffer;
struct CameraBindings;
struct LightBindings;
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
                const ShadowMap& shadow, const Scene& scene, const LightBindings& lights,
                VkImageView indirectDiffuse = VK_NULL_HANDLE);

private:
    void releaseDescriptors() noexcept;
    VkDevice device_;
    VkDescriptorSetLayout gbufferLayout_{};
    VkDescriptorPool pool_{};
    std::vector<VkDescriptorSet> sets_;
    // 按目标格式、是否采样间接光、是否追踪局部光阴影区分管线。
    std::map<std::tuple<VkFormat, bool, bool>, std::unique_ptr<dd_vulkan::GraphicsPipeline>> pipelines_;
};

} // namespace dd_renderer
