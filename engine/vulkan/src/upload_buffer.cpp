#include "dd/vulkan/upload_buffer.h"

#include "dd/vulkan/check_result.h"

#include <cstdint>
#include <cstring>
#include <stdexcept>

namespace dd_vulkan {
namespace {
//选择合适内存类型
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
        throw std::runtime_error("No compatible host-visible memory for buffer");
    }
    return fallback;
}

} // namespace

UploadBuffer::UploadBuffer(VkDevice device, VkPhysicalDevice physicalDevice,
                           VkBufferUsageFlags usage, std::span<const std::byte> data)
    : device_(device), size_(data.size_bytes()) {
    if (data.empty()) {
        throw std::invalid_argument("Upload buffer requires data");
    }
    const VkBufferCreateInfo bufferInfo{
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = data.size_bytes(),
        .usage = usage,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    checkVkResult(vkCreateBuffer(device_, &bufferInfo, nullptr, &buffer_), "vkCreateBuffer");
    try {
        VkMemoryRequirements requirements{};
		//查询这个buffer的内存需求
        vkGetBufferMemoryRequirements(device_, buffer_, &requirements);
        
        VkPhysicalDeviceMemoryProperties properties{};
        //用来查询这块物理设备提供哪些内存类型，以及每种类型具有什么属性。
        vkGetPhysicalDeviceMemoryProperties(physicalDevice, &properties);
        
		//选择一个合适的内存类型来分配内存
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

        hostCoherent_ = (properties.memoryTypes[memoryType].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
        write(data);
    } catch (...) {
        release();
        throw;
    }
}

UploadBuffer::~UploadBuffer() {
    release();
}

void UploadBuffer::write(std::span<const std::byte> data) {
    if (data.size_bytes() > size_) throw std::length_error("Upload exceeds buffer size");
    if (data.empty()) return;
    // CPU端创建指针来接受映射的内存
    void* mapped = nullptr;
    checkVkResult(vkMapMemory(device_, memory_, 0, VK_WHOLE_SIZE, 0, &mapped), "vkMapMemory");
    // CPU进行数据拷贝到GPU映射的内存中
    std::memcpy(mapped, data.data(), data.size_bytes());
    VkResult result = VK_SUCCESS;
    if (!hostCoherent_) {
        const VkMappedMemoryRange range{
            .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, .memory = memory_, .offset = 0, .size = VK_WHOLE_SIZE,
        };
        result = vkFlushMappedMemoryRanges(device_, 1, &range);
    }
    vkUnmapMemory(device_, memory_);
    checkVkResult(result, "vkFlushMappedMemoryRanges");
}

void UploadBuffer::release() noexcept {
    vkDestroyBuffer(device_, buffer_, nullptr);
    vkFreeMemory(device_, memory_, nullptr);
}

VkBuffer UploadBuffer::handle() const noexcept {
    return buffer_;
}

} // namespace dd_vulkan
