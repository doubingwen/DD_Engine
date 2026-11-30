#include "dd/vulkan/vertex_buffer.h"

#include "dd/vulkan/check_result.h"

#include <cstdint>
#include <cstring>
#include <stdexcept>

namespace dd_vulkan {
namespace {

std::uint32_t chooseUploadMemory(const VkPhysicalDeviceMemoryProperties& properties,
                                 std::uint32_t allowedTypes) {
    std::uint32_t fallback = properties.memoryTypeCount;
    for (std::uint32_t i = 0; i < properties.memoryTypeCount; ++i) {
        const auto flags = properties.memoryTypes[i].propertyFlags;
        if ((allowedTypes & (1u << i)) && (flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)) {
            if (flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) {
                return i;
            }
            fallback = i;
        }
    }
    if (fallback == properties.memoryTypeCount) {
        throw std::runtime_error("No compatible host-visible memory for vertex buffer");
    }
    return fallback;
}

} // namespace

VertexBuffer::VertexBuffer(VkDevice device, VkPhysicalDevice physicalDevice,
                           std::span<const std::byte> data) : device_(device) {
    if (data.empty()) {
        throw std::invalid_argument("Vertex buffer requires vertex data");
    }
    const VkBufferCreateInfo bufferInfo{
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = data.size_bytes(),
        .usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    checkVkResult(vkCreateBuffer(device_, &bufferInfo, nullptr, &buffer_), "vkCreateBuffer");
    try {
        VkMemoryRequirements requirements{};
        vkGetBufferMemoryRequirements(device_, buffer_, &requirements);
        VkPhysicalDeviceMemoryProperties properties{};
        vkGetPhysicalDeviceMemoryProperties(physicalDevice, &properties);
        const auto memoryType = chooseUploadMemory(properties, requirements.memoryTypeBits);
        const VkMemoryAllocateInfo allocation{
            .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .allocationSize = requirements.size,
            .memoryTypeIndex = memoryType,
        };
        VkDeviceMemory memory;
        checkVkResult(vkAllocateMemory(device_, &allocation, nullptr, &memory), "vkAllocateMemory");
        memory_ = memory;
        checkVkResult(vkBindBufferMemory(device_, buffer_, memory_, 0), "vkBindBufferMemory");

        void* mapped = nullptr;
        checkVkResult(vkMapMemory(device_, memory_, 0, VK_WHOLE_SIZE, 0, &mapped), "vkMapMemory");
        std::memcpy(mapped, data.data(), data.size_bytes());
        if (!(properties.memoryTypes[memoryType].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) {
            const VkMappedMemoryRange range{
                .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
                .memory = memory_,
                .offset = 0,
                .size = VK_WHOLE_SIZE,
            };
            checkVkResult(vkFlushMappedMemoryRanges(device_, 1, &range), "vkFlushMappedMemoryRanges");
        }
        vkUnmapMemory(device_, memory_);
    } catch (...) {
        release();
        throw;
    }
}

VertexBuffer::~VertexBuffer() {
    release();
}

void VertexBuffer::release() noexcept {
    vkDestroyBuffer(device_, buffer_, nullptr);
    vkFreeMemory(device_, memory_, nullptr);
}

VkBuffer VertexBuffer::handle() const noexcept {
    return buffer_;
}

} // namespace dd_vulkan
