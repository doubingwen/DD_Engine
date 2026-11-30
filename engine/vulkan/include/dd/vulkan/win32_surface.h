#pragma once

#include "dd/vulkan/instance.h"

#include <windows.h>

#include <span>

namespace dd_vulkan {

class Win32Surface {
public:
    [[nodiscard]] static std::span<const char* const> requiredInstanceExtensions() noexcept;

    // The instance and native window must outlive this surface.
    Win32Surface(const Instance& instance, HINSTANCE module, HWND window);
    ~Win32Surface();

    Win32Surface(const Win32Surface&) = delete;
    Win32Surface& operator=(const Win32Surface&) = delete;

    [[nodiscard]] VkSurfaceKHR handle() const noexcept;

private:
    VkInstance instance_;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
};

} // namespace dd_vulkan
