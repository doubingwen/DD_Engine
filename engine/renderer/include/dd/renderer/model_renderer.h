#pragma once

#include "dd/vulkan/swapchain.h"

#include "dd/renderer/scene.h"
#include <array>
#include <cstddef>
#include <memory>

namespace dd_renderer {

class ModelPass;
class ShadowPass;

/// 调度窗口的一帧：获取交换链图像、录制绘制 pass、提交命令并呈现。
class ModelRenderer {
public:
    // 场景和设备都由调用方持有，生命周期须覆盖渲染器。
    ModelRenderer(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice, VkSurfaceKHR surface, const Scene& scene);
    ~ModelRenderer();

    ModelRenderer(const ModelRenderer&) = delete;
    ModelRenderer& operator=(const ModelRenderer&) = delete;

    // Returns true when a frame has been accepted for presentation.
    [[nodiscard]] bool draw(VkExtent2D windowExtent);

private:
    /// 每个帧槽独占命令缓冲和同步对象，提交完成后才复用。
    struct FrameResources {
        VkCommandBuffer commands = VK_NULL_HANDLE;
        VkSemaphore imageAvailable = VK_NULL_HANDLE;
        VkFence submissionFinished = VK_NULL_HANDLE;
    };

    void recordCommands(std::size_t frameIndex, const dd_vulkan::SwapchainImage& image,
                        VkExtent2D extent, VkFormat colorFormat);
    void releaseFrameResources() noexcept;

    const dd_vulkan::Device& device_;
    VkPhysicalDevice physicalDevice_;
    VkSurfaceKHR surface_;
    std::unique_ptr<ShadowPass> shadowPass_;
    std::unique_ptr<ModelPass> modelPass_;
    std::unique_ptr<dd_vulkan::Swapchain> swapchain_;
    VkExtent2D windowExtent_{};
    VkCommandPool commandPool_ = VK_NULL_HANDLE;
    std::array<FrameResources, 2> frames_{};
    std::size_t frameIndex_ = 0;
};

} // namespace dd_renderer
