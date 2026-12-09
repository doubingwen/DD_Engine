#pragma once

#include "dd/renderer/model_camera.h"
#include "dd/vulkan/graphics_pipeline.h"
#include "dd/vulkan/image.h"
#include "dd/vulkan/upload_buffer.h"

#include <cstddef>
#include <memory>
#include <vector>

namespace dd_renderer {

class Scene;

/// LightingPass 的 set 2：binding 0 是级联深度图数组，binding 1 是 CSM 参数。
struct ShadowMap {
    VkDescriptorSetLayout layout;
    VkDescriptorSet set;
};

/// 按相机视距划分方向光阴影，每个帧槽持有独立的级联深度图数组。
class ShadowPass {
public:
    ShadowPass(VkDevice device, VkPhysicalDevice physicalDevice, const Scene& scene, std::size_t frameCount);
    ~ShadowPass();
    // 调用前帧槽已空闲，返回的深度图处于 DEPTH_STENCIL_READ_ONLY_OPTIMAL 布局。
    ShadowMap record(VkCommandBuffer commands, std::size_t frameIndex, VkExtent2D extent);

private:
    struct Frame {
        std::unique_ptr<dd_vulkan::Image> depth;
        std::unique_ptr<dd_vulkan::UploadBuffer> cascadeUniforms;
        VkDescriptorSet set{};
    };
    void releaseDescriptors() noexcept;
    VkDevice device_;
    const Scene& scene_;
    VkFormat depthFormat_;
    std::unique_ptr<dd_vulkan::GraphicsPipeline> pipeline_;
    std::vector<Frame> frames_;
    VkDescriptorSetLayout layout_{};
    VkDescriptorPool pool_{};
};

} // namespace dd_renderer
