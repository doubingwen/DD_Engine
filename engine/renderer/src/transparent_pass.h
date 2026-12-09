#pragma once

#include "dd/renderer/scene.h"
#include "dd/vulkan/graphics_pipeline.h"

#include <map>

namespace dd_renderer {

struct CameraBindings;
struct ShadowMap;

/// 将半透明部件按视空间深度从远到近画入光照颜色图，复用不透明场景的只读深度。
class TransparentPass {
public:
    TransparentPass(VkDevice device, VkFormat depthFormat) : device_(device), depthFormat_(depthFormat) {}
    void record(VkCommandBuffer commands, VkImageView target, VkFormat colorFormat, VkImageView depth,
                VkExtent2D extent, const Scene& scene, const Matrix4& view,
                const CameraBindings& camera, const ShadowMap& shadow);

private:
    VkDevice device_;
    VkFormat depthFormat_;
    std::map<VkFormat, std::unique_ptr<dd_vulkan::GraphicsPipeline>> pipelines_;
};

} // namespace dd_renderer
