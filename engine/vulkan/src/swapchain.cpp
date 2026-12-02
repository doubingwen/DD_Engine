#include "dd/vulkan/swapchain.h"

#include "vulkan_query.h"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace dd_vulkan {
namespace {

VkSurfaceFormatKHR chooseSurfaceFormat(VkPhysicalDevice device, VkSurfaceKHR surface) {
    const auto formats = queryVkList<VkSurfaceFormatKHR>(
        [device, surface](std::uint32_t* count, VkSurfaceFormatKHR* items) {
            return vkGetPhysicalDeviceSurfaceFormatsKHR(device, surface, count, items);
        },
        "vkGetPhysicalDeviceSurfaceFormatsKHR");
    if (formats.empty()) {
        throw std::runtime_error("The surface does not report any swapchain formats");
    }

    for (const auto& format : formats) {
        if (format.format == VK_FORMAT_B8G8R8A8_SRGB && format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            return format;
        }
    }
    return formats.front();
}

VkCompositeAlphaFlagBitsKHR chooseCompositeAlpha(VkCompositeAlphaFlagsKHR supported) {
    constexpr VkCompositeAlphaFlagBitsKHR modes[] = {
        VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
        VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
        VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR,
        VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR,
    };
    for (const auto mode : modes) {
        if ((supported & mode) != 0) {
            return mode;
        }
    }
    throw std::runtime_error("The surface does not report a composite alpha mode");
}

} // namespace

Swapchain::Swapchain(const Device& device, VkPhysicalDevice physicalDevice,
                     VkSurfaceKHR surface, VkExtent2D windowExtent)
    : device_(device.handle()) {
    VkSurfaceCapabilitiesKHR capabilities{};
    checkVkResult(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physicalDevice, surface, &capabilities),
                  "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");

    extent_ = capabilities.currentExtent;
    if (extent_.width == std::numeric_limits<std::uint32_t>::max()) {
        extent_.width = std::clamp(windowExtent.width, capabilities.minImageExtent.width,
                                   capabilities.maxImageExtent.width);
        extent_.height = std::clamp(windowExtent.height, capabilities.minImageExtent.height,
                                    capabilities.maxImageExtent.height);
    }
    if (extent_.width == 0 || extent_.height == 0) {
        return;
    }

    const VkSurfaceFormatKHR format = chooseSurfaceFormat(physicalDevice, surface);
    colorFormat_ = format.format;
    std::uint32_t imageCount = capabilities.minImageCount;
    if (capabilities.maxImageCount == 0 || imageCount < capabilities.maxImageCount) {
        ++imageCount;
    }

    const std::uint32_t queueFamilies[] = {device.graphicsQueueFamilyIndex(), device.presentQueueFamilyIndex()};
    const bool sharedFamily = queueFamilies[0] == queueFamilies[1];
    const VkSwapchainCreateInfoKHR createInfo{
        .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
        .surface = surface,
        .minImageCount = imageCount,
        .imageFormat = format.format,
        .imageColorSpace = format.colorSpace,
        .imageExtent = extent_,
        .imageArrayLayers = 1,
        .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
        .imageSharingMode = sharedFamily ? VK_SHARING_MODE_EXCLUSIVE : VK_SHARING_MODE_CONCURRENT,
        .queueFamilyIndexCount = sharedFamily ? 0u : 2u,
        .pQueueFamilyIndices = sharedFamily ? nullptr : queueFamilies,
        .preTransform = capabilities.currentTransform,
        .compositeAlpha = chooseCompositeAlpha(capabilities.supportedCompositeAlpha),
        .presentMode = VK_PRESENT_MODE_FIFO_KHR,
        .clipped = VK_TRUE,
    };
    checkVkResult(vkCreateSwapchainKHR(device_, &createInfo, nullptr, &swapchain_), "vkCreateSwapchainKHR");

    try {
        const auto handles = queryVkList<VkImage>(
            [this](std::uint32_t* count, VkImage* items) {
                return vkGetSwapchainImagesKHR(device_, swapchain_, count, items);
            },
            "vkGetSwapchainImagesKHR");
        images_.resize(handles.size());
        const VkSemaphoreCreateInfo semaphoreInfo{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        for (std::size_t index = 0; index < handles.size(); ++index) {
            auto& image = images_[index];
            image.handle = handles[index];
            const VkImageViewCreateInfo viewInfo{
                .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                .image = image.handle,
                .viewType = VK_IMAGE_VIEW_TYPE_2D,
                .format = format.format,
                .subresourceRange = {
                    .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                    .levelCount = 1,
                    .layerCount = 1,
                },
            };
            checkVkResult(vkCreateImageView(device_, &viewInfo, nullptr, &image.view), "vkCreateImageView");
            checkVkResult(vkCreateSemaphore(device_, &semaphoreInfo, nullptr, &image.readyForPresent), "vkCreateSemaphore(present)");
        }
    } catch (...) {
        release();
        throw;
    }
}

Swapchain::~Swapchain() {
    release();
}

void Swapchain::release() noexcept {
    for (const auto& image : images_) {
        vkDestroySemaphore(device_, image.readyForPresent, nullptr);
        vkDestroyImageView(device_, image.view, nullptr);
    }
    vkDestroySwapchainKHR(device_, swapchain_, nullptr);
}

VkSwapchainKHR Swapchain::handle() const noexcept {
    return swapchain_;
}

VkExtent2D Swapchain::extent() const noexcept {
    return extent_;
}

VkFormat Swapchain::colorFormat() const noexcept {
    return colorFormat_;
}

const SwapchainImage& Swapchain::image(std::uint32_t index) const noexcept {
    return images_[index];
}

} // namespace dd_vulkan
