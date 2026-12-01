#pragma once

#include <vulkan/vulkan.h>

#include <span>

namespace dd_vulkan {

/// 管理 Vulkan 实例和所需的实例扩展，并在启用验证时接收调试消息。
class Instance {
public:
    explicit Instance(bool enableValidation, std::span<const char* const> requiredExtensions = {});
    ~Instance();

    //禁止复制与拷贝
    Instance(const Instance&) = delete;
    Instance& operator=(const Instance&) = delete;

    [[nodiscard]] VkInstance handle() const noexcept;

private:
    VkInstance instance_ = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT debugMessenger_ = VK_NULL_HANDLE;
    PFN_vkDestroyDebugUtilsMessengerEXT destroyDebugMessenger_ = nullptr;
};

} // namespace dd_vulkan
