#pragma once

#include "camera_gpu_resources.h"
#include "dd/vulkan/graphics_pipeline.h"
#include "dd/vulkan/image.h"

#include <memory>
#include <vector>

namespace dd_renderer {

class Scene;
struct ShadowMap;

/// 将场景物体绘制到颜色附件，管理模型管线、相机描述符和每个帧槽的深度图。
class ModelPass {
public:
    ModelPass(VkDevice device, VkPhysicalDevice physicalDevice, const Scene& scene, std::uint32_t frameCount);

    // 调用方已等到帧槽空闲，命令缓冲正在录制，颜色图像处于 COLOR_ATTACHMENT_OPTIMAL。
    void record(VkCommandBuffer commands, std::size_t frameIndex, VkImageView colorView,
                VkExtent2D extent, VkFormat colorFormat, const ShadowMap& shadow);

private:
    void drawObjects(VkCommandBuffer commands, VkDescriptorSet cameraSet, VkDescriptorSet shadowSet) const;

    VkDevice device_;
    VkPhysicalDevice physicalDevice_;
    const Scene& scene_;
    CameraGpuResources cameraResources_;
    std::vector<std::unique_ptr<dd_vulkan::Image>> depthImages_;
    std::unique_ptr<dd_vulkan::GraphicsPipeline> pipeline_;
};

} // namespace dd_renderer
