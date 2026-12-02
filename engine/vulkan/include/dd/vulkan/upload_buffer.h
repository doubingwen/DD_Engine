#pragma once

#include <vulkan/vulkan.h>

#include <cstddef>
#include <span>

namespace dd_vulkan {

/// 创建指定用途的 VkBuffer，分配并绑定 CPU 可写的内存，在构造时将传入的数据复制进去。
class UploadBuffer {
public:
    UploadBuffer(VkDevice device, VkPhysicalDevice physicalDevice,
                 VkBufferUsageFlags usage, std::span<const std::byte> data);
    ~UploadBuffer();

    UploadBuffer(const UploadBuffer&) = delete;
    UploadBuffer& operator=(const UploadBuffer&) = delete;

    [[nodiscard]] VkBuffer handle() const noexcept;
    // 从偏移 0 写入；调用方须先等 GPU 完成对这块缓冲的上一次使用。
    void write(std::span<const std::byte> data);

private:
    void release() noexcept;

    VkDevice device_;
    std::size_t size_;
    bool hostCoherent_ = false;
    VkBuffer buffer_ = VK_NULL_HANDLE;
    VkDeviceMemory memory_ = VK_NULL_HANDLE;
};

} // namespace dd_vulkan
