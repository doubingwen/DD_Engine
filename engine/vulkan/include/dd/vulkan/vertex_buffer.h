#pragma once

#include "dd/vulkan/upload_buffer.h"

namespace dd_vulkan {

/// 用 UploadBuffer 上传顶点数据，提供可绑定到顶点输入槽的 VkBuffer。
class VertexBuffer {
public:
    VertexBuffer(VkDevice device, VkPhysicalDevice physicalDevice, std::span<const std::byte> data);

    VertexBuffer(const VertexBuffer&) = delete;
    VertexBuffer& operator=(const VertexBuffer&) = delete;

    [[nodiscard]] VkBuffer handle() const noexcept;

private:
    UploadBuffer buffer_;
};

} // namespace dd_vulkan
