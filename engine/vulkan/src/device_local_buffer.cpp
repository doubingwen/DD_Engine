#include "dd/vulkan/device_local_buffer.h"
#include "dd/vulkan/check_result.h"
#include "dd/vulkan/device.h"

#include <cstdint>
#include <stdexcept>

namespace dd_vulkan {
namespace {

std::uint32_t deviceLocalMemoryType(VkPhysicalDevice physicalDevice, std::uint32_t allowedTypes) {
    VkPhysicalDeviceMemoryProperties properties{};
    vkGetPhysicalDeviceMemoryProperties(physicalDevice, &properties);
    for (std::uint32_t i = 0; i < properties.memoryTypeCount; ++i) {
        if ((allowedTypes & (1u << i)) && (properties.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))
            return i;
    }
    throw std::runtime_error("No compatible device-local buffer memory");
}

} // namespace

void initializeDeviceLocalBuffers(const Device& device, std::span<const VkBuffer> buffersToClear,
                                  std::span<const BufferUpload> uploads) {
    const auto recordBufferTransfers = [buffersToClear, uploads](VkCommandBuffer commands) {
        for (VkBuffer buffer : buffersToClear) {
            vkCmdFillBuffer(commands, buffer, 0, VK_WHOLE_SIZE, 0);
        }
        for (const BufferUpload& upload : uploads) {
            const VkBufferCopy copy{.size = upload.size};
            vkCmdCopyBuffer(commands, upload.source, upload.destination, 1, &copy);
        }
        // 同一队列的后续命令都能读到上传结果，包括构建加速结构时读取顶点和索引。
        const VkMemoryBarrier barrier{.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT};
        vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                             0, 1, &barrier, 0, nullptr, 0, nullptr);
    };
    device.submitUploadAndWait(recordBufferTransfers);
}

DeviceLocalBuffer::DeviceLocalBuffer(VkDevice device, VkPhysicalDevice physicalDevice, VkDeviceSize size,
                                     VkBufferUsageFlags usage) : device_(device) {
    if (size == 0) throw std::invalid_argument("Device-local buffer requires a nonzero size");
    const VkBufferCreateInfo info{.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size,
        .usage = usage, .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
    checkVkResult(vkCreateBuffer(device_, &info, nullptr, &buffer_), "vkCreateBuffer(device local)");
    try {
        VkMemoryRequirements requirements{};
        vkGetBufferMemoryRequirements(device_, buffer_, &requirements);
        // 通过设备地址读取缓冲时，缓冲用途和底层内存都要开启设备地址支持。
        const VkMemoryAllocateFlagsInfo addressFlags{
            .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO,
            .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT,
        };
        const VkMemoryAllocateInfo allocation{.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .pNext = (usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) ? &addressFlags : nullptr,
            .allocationSize = requirements.size, .memoryTypeIndex = deviceLocalMemoryType(physicalDevice, requirements.memoryTypeBits)};
        VkDeviceMemory allocated;
        checkVkResult(vkAllocateMemory(device_, &allocation, nullptr, &allocated), "vkAllocateMemory(device local)");
        memory_ = allocated;
        checkVkResult(vkBindBufferMemory(device_, buffer_, memory_, 0), "vkBindBufferMemory(device local)");
    } catch (...) {
        release();
        throw;
    }
}

DeviceLocalBuffer::~DeviceLocalBuffer() { release(); }

void DeviceLocalBuffer::release() noexcept {
    vkDestroyBuffer(device_, buffer_, nullptr);
    vkFreeMemory(device_, memory_, nullptr);
}

} // namespace dd_vulkan
