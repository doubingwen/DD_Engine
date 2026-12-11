#pragma once

#include "dd/vulkan/physical_device.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace dd_vulkan {

/// 选择物理设备和队列族，创建逻辑设备，并提供图形队列和呈现队列。
class Device {
public:
    // The instance used to enumerate the physical devices must outlive this device.
    explicit Device(const std::vector<PhysicalDeviceInfo>& physicalDevices, VkSurfaceKHR surface = VK_NULL_HANDLE);
    ~Device();

    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;

    [[nodiscard]] std::size_t physicalDeviceIndex() const noexcept;
    [[nodiscard]] std::uint32_t graphicsQueueFamilyIndex() const noexcept;
    [[nodiscard]] std::uint32_t presentQueueFamilyIndex() const noexcept;
    [[nodiscard]] VkDevice handle() const noexcept;
    [[nodiscard]] VkQueue graphicsQueue() const noexcept;
    [[nodiscard]] VkQueue presentQueue() const noexcept;
    [[nodiscard]] float maxSamplerAnisotropy() const noexcept;

    /// 录制一次性上传命令，提交到图形队列，等本次提交完成后返回。
    void submitUploadAndWait(const std::function<void(VkCommandBuffer)>& recordCommands) const;

private:
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue graphicsQueue_ = VK_NULL_HANDLE;
    VkQueue presentQueue_ = VK_NULL_HANDLE;
    std::size_t physicalDeviceIndex_ = 0;
    std::uint32_t graphicsQueueFamilyIndex_ = 0;
    std::uint32_t presentQueueFamilyIndex_ = 0;
    float maxSamplerAnisotropy_ = 1.0f;
};

} // namespace dd_vulkan
