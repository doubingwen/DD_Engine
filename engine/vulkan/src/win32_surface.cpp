#include "dd/vulkan/win32_surface.h"

#include <vulkan/vulkan_win32.h>

#include <stdexcept>
#include <string>

namespace dd_vulkan {

std::span<const char* const> Win32Surface::requiredInstanceExtensions() noexcept {
    static constexpr const char* extensions[] = {
        VK_KHR_SURFACE_EXTENSION_NAME,
        VK_KHR_WIN32_SURFACE_EXTENSION_NAME,
    };
    return extensions;
}

Win32Surface::Win32Surface(const Instance& instance, HINSTANCE module, HWND window)
    : instance_(instance.handle()) {
    const VkWin32SurfaceCreateInfoKHR createInfo{
        .sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR,
        .hinstance = module,
        .hwnd = window,
    };
    const VkResult result = vkCreateWin32SurfaceKHR(instance_, &createInfo, nullptr, &surface_);
    if (result != VK_SUCCESS) {
        throw std::runtime_error("vkCreateWin32SurfaceKHR failed with VkResult " + std::to_string(result));
    }
}

Win32Surface::~Win32Surface() {
    vkDestroySurfaceKHR(instance_, surface_, nullptr);
}

VkSurfaceKHR Win32Surface::handle() const noexcept {
    return surface_;
}

} // namespace dd_vulkan
