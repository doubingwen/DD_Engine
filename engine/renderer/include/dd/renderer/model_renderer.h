#pragma once

#include "dd/vulkan/graphics_pipeline.h"
#include "dd/vulkan/swapchain.h"
#include "dd/vulkan/upload_buffer.h"
#include "dd/vulkan/vertex_buffer.h"

#include "dd/renderer/model.h"
#include "dd/vulkan/image.h"
#include <memory>

namespace dd_renderer {

class ModelTexture;

/// 管理模型的绘制资源，每帧获取交换链图像，绘制带纹理和深度测试的模型并提交显示。
class ModelRenderer {
public:
    ModelRenderer(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice, VkSurfaceKHR surface, const Model& model);
    ~ModelRenderer();

    ModelRenderer(const ModelRenderer&) = delete;
    ModelRenderer& operator=(const ModelRenderer&) = delete;

    // Returns true when a frame has been accepted for presentation.
    [[nodiscard]] bool draw(VkExtent2D windowExtent);

private:
    void recordCommands(const dd_vulkan::SwapchainImage& image, VkExtent2D extent) const;
    void releaseFrameResources() noexcept;

    const dd_vulkan::Device& device_;
    VkPhysicalDevice physicalDevice_;
    VkSurfaceKHR surface_;
    dd_vulkan::VertexBuffer vertexBuffer_;
    dd_vulkan::UploadBuffer indexBuffer_;
    std::uint32_t indexCount_;
    std::array<float, 3> center_;
    float radius_;
    std::unique_ptr<ModelTexture> texture_;
    std::unique_ptr<dd_vulkan::Image> depth_;
    std::unique_ptr<dd_vulkan::Swapchain> swapchain_;
    std::unique_ptr<dd_vulkan::GraphicsPipeline> pipeline_;
    VkExtent2D windowExtent_{};
    VkCommandPool commandPool_ = VK_NULL_HANDLE;
    VkCommandBuffer commandBuffer_ = VK_NULL_HANDLE;
    VkSemaphore imageAvailable_ = VK_NULL_HANDLE;
    VkFence renderFinished_ = VK_NULL_HANDLE;
};

} // namespace dd_renderer
