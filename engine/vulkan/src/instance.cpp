#include "dd/vulkan/instance.h"

#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

namespace dd_vulkan {
namespace {

VKAPI_ATTR VkBool32 VKAPI_CALL logDebugMessage(
    VkDebugUtilsMessageSeverityFlagBitsEXT severity,
    VkDebugUtilsMessageTypeFlagsEXT,
    const VkDebugUtilsMessengerCallbackDataEXT* data,
    void*) {
    const char* level = severity == VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT
        ? "error" : "warning";
    std::fprintf(stderr, "[Vulkan %s] %s\n", level, data->pMessage);
    return VK_FALSE;
}

} // namespace

Instance::Instance(bool enableValidation, std::span<const char* const> requiredExtensions) {
    const VkApplicationInfo applicationInfo{
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .pEngineName = "DD_Engine",
        .apiVersion = VK_API_VERSION_1_3,
    };

    const VkDebugUtilsMessengerCreateInfoEXT debugInfo{
        .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
        .messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT
            | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
        .messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT
            | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT
            | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT,
        .pfnUserCallback = logDebugMessage,
    };

    const char* const layers[] = {"VK_LAYER_KHRONOS_validation"};
    std::vector<const char*> extensions(requiredExtensions.begin(), requiredExtensions.end());
    VkInstanceCreateInfo instanceInfo{
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pApplicationInfo = &applicationInfo,
    };
    if (enableValidation) {
        // Report warnings and errors during instance creation and destruction as well.
        instanceInfo.pNext = &debugInfo;
        instanceInfo.enabledLayerCount = 1;
        instanceInfo.ppEnabledLayerNames = layers;
        extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    }
    instanceInfo.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
    instanceInfo.ppEnabledExtensionNames = extensions.data();

    const VkResult result = vkCreateInstance(&instanceInfo, nullptr, &instance_);
    if (result == VK_ERROR_LAYER_NOT_PRESENT && enableValidation) {
        throw std::runtime_error("vkCreateInstance could not find VK_LAYER_KHRONOS_validation");
    }
    if (result != VK_SUCCESS) {
        throw std::runtime_error("vkCreateInstance failed with VkResult " + std::to_string(result));
    }

    if (!enableValidation) {
        return;
    }

    try {
        const auto createDebugMessenger = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance_, "vkCreateDebugUtilsMessengerEXT"));
        destroyDebugMessenger_ = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance_, "vkDestroyDebugUtilsMessengerEXT"));

        if (!createDebugMessenger || !destroyDebugMessenger_) {
            throw std::runtime_error("Could not load VK_EXT_debug_utils commands");
        }

        const VkResult debugResult = createDebugMessenger(
            instance_, &debugInfo, nullptr, &debugMessenger_);
        if (debugResult != VK_SUCCESS) {
            throw std::runtime_error(
                "vkCreateDebugUtilsMessengerEXT failed with VkResult " + std::to_string(debugResult));
        }
    } catch (...) {
        // A failed constructor does not run the Instance destructor.
        vkDestroyInstance(instance_, nullptr);
        throw;
    }
}

Instance::~Instance() {
    if (debugMessenger_ != VK_NULL_HANDLE) {
        destroyDebugMessenger_(instance_, debugMessenger_, nullptr);
    }
    vkDestroyInstance(instance_, nullptr);
}

VkInstance Instance::handle() const noexcept {
    return instance_;
}

} // namespace dd_vulkan
