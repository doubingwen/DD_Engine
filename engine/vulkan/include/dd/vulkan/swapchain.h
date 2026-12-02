#pragma once

#include "dd/vulkan/device.h"

#include <cstdint>
#include <vector>

namespace dd_vulkan {

/// 保存交换链图像及其视图；每张图像有独立的信号量供呈现队列等待。
struct SwapchainImage {
    VkImage handle = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkSemaphore readyForPresent = VK_NULL_HANDLE;
};

/// 为窗口表面创建交换链和各张图像的视图，提供渲染所需的图像、格式和尺寸。
class Swapchain {
public:
    Swapchain(const Device& device, VkPhysicalDevice physicalDevice,
              VkSurfaceKHR surface, VkExtent2D windowExtent);
    ~Swapchain();

    Swapchain(const Swapchain&) = delete;
    Swapchain& operator=(const Swapchain&) = delete;

    [[nodiscard]] VkSwapchainKHR handle() const noexcept;
    [[nodiscard]] VkExtent2D extent() const noexcept;
    [[nodiscard]] VkFormat colorFormat() const noexcept;
    [[nodiscard]] const SwapchainImage& image(std::uint32_t index) const noexcept;

private:
    void release() noexcept;

    VkDevice device_;
    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    VkExtent2D extent_{};
    VkFormat colorFormat_ = VK_FORMAT_UNDEFINED;
    std::vector<SwapchainImage> images_;
};

} // namespace dd_vulkan
