#include "dd/vulkan/mesh_buffers.h"
#include "dd/vulkan/upload_buffer.h"

namespace dd_vulkan {
namespace {

VkBufferUsageFlags meshUsage(const Device& device, VkBufferUsageFlags usage) {
    // 光栅化和 BLAS 构建共用同一份顶点与索引数据。
    if (device.supportsRayQuery()) {
        usage |= VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
                 VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    }
    return usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
}

} // namespace

MeshBuffers::MeshBuffers(const Device& device, VkPhysicalDevice physicalDevice,
                         std::span<const std::byte> vertexData, std::span<const std::byte> indexData)
    : vertices_(device.handle(), physicalDevice, vertexData.size_bytes(),
                meshUsage(device, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT)),
      indices_(device.handle(), physicalDevice, indexData.size_bytes(),
               meshUsage(device, VK_BUFFER_USAGE_INDEX_BUFFER_BIT)) {
    //这是我们要创建申请一个系统内存的vkbuffer
    //本来想直接将data送给显存，问题是这种内存很少一般用于常量例如模型变换传入的值
    //只能走 vkbuffer copy vkbuffer方案
    const UploadBuffer vertexStaging(device.handle(), physicalDevice, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, vertexData);
    const UploadBuffer indexStaging(device.handle(), physicalDevice, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, indexData);

    const BufferUpload uploads[] = {
        {vertexStaging.handle(), vertices_.handle(), vertexData.size_bytes()},
        {indexStaging.handle(), indices_.handle(), indexData.size_bytes()},
    };
    initializeDeviceLocalBuffers(device, {}, uploads);
}

} // namespace dd_vulkan
