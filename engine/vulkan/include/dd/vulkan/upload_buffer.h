#pragma once

#include <vulkan/vulkan.h>

#include <cstddef>
#include <span>

namespace dd_vulkan {

class UploadBuffer {
public:
    UploadBuffer(VkDevice device, VkPhysicalDevice physicalDevice,
                 VkBufferUsageFlags usage, std::span<const std::byte> data);
    ~UploadBuffer();

    UploadBuffer(const UploadBuffer&) = delete;
    UploadBuffer& operator=(const UploadBuffer&) = delete;

    [[nodiscard]] VkBuffer handle() const noexcept;

private:
    void release() noexcept;

    VkDevice device_;
    VkBuffer buffer_ = VK_NULL_HANDLE;
    VkDeviceMemory memory_ = VK_NULL_HANDLE;
};

} // namespace dd_vulkan
