#include "dd/vulkan/mesh_buffers.h"
#include "dd/vulkan/upload_buffer.h"

namespace dd_vulkan {

MeshBuffers::MeshBuffers(const Device& device, VkPhysicalDevice physicalDevice,
                         std::span<const std::byte> vertexData, std::span<const std::byte> indexData)
    : vertices_(device.handle(), physicalDevice, vertexData.size_bytes(),
                VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT),
      indices_(device.handle(), physicalDevice, indexData.size_bytes(),
               VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT) {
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
