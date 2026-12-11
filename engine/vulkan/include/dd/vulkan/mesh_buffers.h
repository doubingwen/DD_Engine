#pragma once

#include "dd/vulkan/device.h"
#include "dd/vulkan/device_local_buffer.h"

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

    [[nodiscard]] VkBuffer vertexBuffer() const noexcept { return vertices_.handle(); }
    [[nodiscard]] VkBuffer indexBuffer() const noexcept { return indices_.handle(); }

private:
    DeviceLocalBuffer vertices_;
    DeviceLocalBuffer indices_;
};

} // namespace dd_vulkan
