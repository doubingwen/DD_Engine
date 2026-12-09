#pragma once

#include "dd/vulkan/device.h"
#include <vulkan/vulkan.h>

#include <cstddef>
#include <span>

namespace dd_vulkan {

///将系统内存的数据上传到GPU显存上
/// 加载时一次提交顶点和索引的复制，之后绘制只读取设备本地缓冲。
class MeshBuffers {
public:
    MeshBuffers(const Device& device, VkPhysicalDevice physicalDevice,
                std::span<const std::byte> vertexData, std::span<const std::byte> indexData);
    MeshBuffers(const MeshBuffers&) = delete;
    MeshBuffers& operator=(const MeshBuffers&) = delete;

    [[nodiscard]] VkBuffer vertexBuffer() const noexcept { return vertices_.handle; }
    [[nodiscard]] VkBuffer indexBuffer() const noexcept { return indices_.handle; }

private:
    /// 一块 GPU 缓冲及其绑定的设备本地内存。
    struct DeviceBuffer {
        DeviceBuffer() = default;
        ~DeviceBuffer();
        DeviceBuffer(const DeviceBuffer&) = delete;
        DeviceBuffer& operator=(const DeviceBuffer&) = delete;

        void allocate(VkDevice deviceHandle, VkPhysicalDevice physicalDevice, VkDeviceSize size, VkBufferUsageFlags usage);

        VkDevice device = VK_NULL_HANDLE;
        VkBuffer handle = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
    };

    DeviceBuffer vertices_;
    DeviceBuffer indices_;
};

} // namespace dd_vulkan
