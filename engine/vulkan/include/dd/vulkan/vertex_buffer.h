#pragma once

#include <vulkan/vulkan.h>

#include <cstddef>
#include <span>

namespace dd_vulkan {

class VertexBuffer {
public:
    VertexBuffer(VkDevice device, VkPhysicalDevice physicalDevice, std::span<const std::byte> data);
    ~VertexBuffer();

    VertexBuffer(const VertexBuffer&) = delete;
    VertexBuffer& operator=(const VertexBuffer&) = delete;

    [[nodiscard]] VkBuffer handle() const noexcept;

private:
    void release() noexcept;

    VkDevice device_;
    VkBuffer buffer_ = VK_NULL_HANDLE;
    VkDeviceMemory memory_ = VK_NULL_HANDLE;
};

} // namespace dd_vulkan
