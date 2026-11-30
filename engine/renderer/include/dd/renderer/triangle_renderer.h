#pragma once

#include "dd/vulkan/graphics_pipeline.h"
#include "dd/vulkan/swapchain.h"
#include "dd/vulkan/upload_buffer.h"
#include "dd/vulkan/vertex_buffer.h"

#include <chrono>
#include <memory>

namespace dd_renderer {

class TriangleRenderer {
public:
    TriangleRenderer(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice, VkSurfaceKHR surface);
    ~TriangleRenderer();

    TriangleRenderer(const TriangleRenderer&) = delete;
    TriangleRenderer& operator=(const TriangleRenderer&) = delete;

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
    const std::chrono::steady_clock::time_point animationStart_ = std::chrono::steady_clock::now();
    std::unique_ptr<dd_vulkan::Swapchain> swapchain_;
    std::unique_ptr<dd_vulkan::GraphicsPipeline> pipeline_;
    VkExtent2D windowExtent_{};
    VkCommandPool commandPool_ = VK_NULL_HANDLE;
    VkCommandBuffer commandBuffer_ = VK_NULL_HANDLE;
    VkSemaphore imageAvailable_ = VK_NULL_HANDLE;
    VkFence renderFinished_ = VK_NULL_HANDLE;
};

} // namespace dd_renderer
