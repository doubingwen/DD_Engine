#pragma once

#include "dd/vulkan/swapchain.h"

#include <memory>

namespace dd_vulkan {

class ClearRenderer {
public:
    ClearRenderer(const Device& device, VkPhysicalDevice physicalDevice, VkSurfaceKHR surface);
    ~ClearRenderer();

    ClearRenderer(const ClearRenderer&) = delete;
    ClearRenderer& operator=(const ClearRenderer&) = delete;

    // Returns true when a frame has been accepted for presentation.
    [[nodiscard]] bool draw(VkExtent2D windowExtent);

private:
    void recordCommands(const SwapchainImage& image, VkExtent2D extent) const;
    void releaseFrameResources() noexcept;

    const Device& device_;
    VkPhysicalDevice physicalDevice_;
    VkSurfaceKHR surface_;
    std::unique_ptr<Swapchain> swapchain_;
    VkExtent2D windowExtent_{};
    VkCommandPool commandPool_ = VK_NULL_HANDLE;
    VkCommandBuffer commandBuffer_ = VK_NULL_HANDLE;
    VkSemaphore imageAvailable_ = VK_NULL_HANDLE;
    VkFence renderFinished_ = VK_NULL_HANDLE;
};

} // namespace dd_vulkan
