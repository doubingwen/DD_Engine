#pragma once

#include <vulkan/vulkan.h>

#include <span>

namespace dd_vulkan {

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
