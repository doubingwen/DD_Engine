#pragma once

#include "dd/renderer/model_camera.h"
#include "dd/vulkan/graphics_pipeline.h"
#include "dd/vulkan/image.h"

#include <cstddef>
#include <memory>
#include <vector>

namespace dd_renderer {

class Scene;

/// 同一帧的阴影图视图与世界到光源裁剪空间的变换，供后续 pass 取样。
struct ShadowMap {
    VkImageView view;
    Matrix4 lightViewProjection;
};

/// 从场景方向光视角绘制所有不透明物体，每个帧槽保存一张独立的深度图。
class ShadowPass {
public:
    ShadowPass(VkDevice device, VkPhysicalDevice physicalDevice, const Scene& scene, std::size_t frameCount);
    // 调用前帧槽已空闲，返回的深度图处于 DEPTH_STENCIL_READ_ONLY_OPTIMAL 布局。
    ShadowMap record(VkCommandBuffer commands, std::size_t frameIndex) const;

private:
    const Scene& scene_;
    VkFormat depthFormat_;
    dd_vulkan::GraphicsPipeline pipeline_;
    std::vector<std::unique_ptr<dd_vulkan::Image>> maps_;
};

} // namespace dd_renderer
