#include "dd/vulkan/vertex_buffer.h"

namespace dd_vulkan {

VertexBuffer::VertexBuffer(VkDevice device, VkPhysicalDevice physicalDevice, std::span<const std::byte> data)
    : buffer_(device, physicalDevice, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, data) {}

VkBuffer VertexBuffer::handle() const noexcept {
    return buffer_.handle();
}

} // namespace dd_vulkan
