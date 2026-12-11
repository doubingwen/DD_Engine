#pragma once

#include <vulkan/vulkan.h>
#include <span>

namespace dd_vulkan {

class Device;

/// 将暂存缓冲开头的 size 字节复制到目标缓冲的开头。
struct BufferUpload {
    VkBuffer source;
    VkBuffer destination;
    VkDeviceSize size;
};

/// 一次提交整块清零和上传操作，等图形队列完成本次提交后返回。
void initializeDeviceLocalBuffers(const Device& device, std::span<const VkBuffer> buffersToClear,
                                  std::span<const BufferUpload> uploads);

/// 持有绑定 DEVICE_LOCAL 内存的缓冲；创建者指定顶点、存储或传输等用途。
class DeviceLocalBuffer {
public:
    DeviceLocalBuffer(VkDevice device, VkPhysicalDevice physicalDevice, VkDeviceSize size, VkBufferUsageFlags usage);
    ~DeviceLocalBuffer();
    DeviceLocalBuffer(const DeviceLocalBuffer&) = delete;
    DeviceLocalBuffer& operator=(const DeviceLocalBuffer&) = delete;

    [[nodiscard]] VkBuffer handle() const noexcept { return buffer_; }

private:
    void release() noexcept;
    VkDevice device_;
    VkBuffer buffer_ = VK_NULL_HANDLE;
    VkDeviceMemory memory_ = VK_NULL_HANDLE;
};

} // namespace dd_vulkan
