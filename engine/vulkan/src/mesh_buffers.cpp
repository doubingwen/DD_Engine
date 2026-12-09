#include "dd/vulkan/mesh_buffers.h"
#include "dd/vulkan/check_result.h"
#include "dd/vulkan/upload_buffer.h"

#include <cstdint>
#include <limits>
#include <stdexcept>

namespace dd_vulkan {
namespace {

std::uint32_t deviceLocalMemoryType(VkPhysicalDevice physicalDevice, std::uint32_t allowedTypes) {
    VkPhysicalDeviceMemoryProperties properties{};
    vkGetPhysicalDeviceMemoryProperties(physicalDevice, &properties);
    for (std::uint32_t i = 0; i < properties.memoryTypeCount; ++i) {
        if ((allowedTypes & (1u << i)) && (properties.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) {
            return i;
        }
    }
    throw std::runtime_error("No compatible device-local memory for geometry");
}

/// 持有这次上传的临时命令池和完成栅栏，命令缓冲随池释放。
struct UploadCommands {
    VkDevice device;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkFence finished = VK_NULL_HANDLE;

    ~UploadCommands() {
        vkDestroyFence(device, finished, nullptr);
        vkDestroyCommandPool(device, pool, nullptr);
    }
};

} // namespace

void MeshBuffers::DeviceBuffer::allocate(VkDevice deviceHandle, VkPhysicalDevice physicalDevice,
                                         VkDeviceSize size, VkBufferUsageFlags usage) {
    if (size == 0) throw std::invalid_argument("Geometry buffer requires data");
    device = deviceHandle;
    const VkBufferCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size,
        .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT | usage, .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    VkBuffer buffer;
    checkVkResult(vkCreateBuffer(device, &info, nullptr, &buffer), "vkCreateBuffer(geometry)");
    handle = buffer;
    VkMemoryRequirements requirements{};
    vkGetBufferMemoryRequirements(device, handle, &requirements);
    const VkMemoryAllocateInfo allocation{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = requirements.size,
        .memoryTypeIndex = deviceLocalMemoryType(physicalDevice, requirements.memoryTypeBits),
    };
    VkDeviceMemory allocated;
    checkVkResult(vkAllocateMemory(device, &allocation, nullptr, &allocated), "vkAllocateMemory(geometry)");
    memory = allocated;
    checkVkResult(vkBindBufferMemory(device, handle, memory, 0), "vkBindBufferMemory(geometry)");
}

MeshBuffers::DeviceBuffer::~DeviceBuffer() {
    if (device == VK_NULL_HANDLE) return;
    vkDestroyBuffer(device, handle, nullptr);
    vkFreeMemory(device, memory, nullptr);
}

MeshBuffers::MeshBuffers(const Device& device, VkPhysicalDevice physicalDevice,
                         std::span<const std::byte> vertexData, std::span<const std::byte> indexData) {
    const VkDevice handle = device.handle();
    vertices_.allocate(handle, physicalDevice, vertexData.size_bytes(), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    indices_.allocate(handle, physicalDevice, indexData.size_bytes(), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);

    //这是我们要创建申请一个系统内存的vkbuffer
    //本来想直接将data送给显存，问题是这种内存很少一般用于常量例如模型变换传入的值
    //只能走 vkbuffer copy vkbuffer方案
    const UploadBuffer vertexStaging(handle, physicalDevice, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, vertexData);
    const UploadBuffer indexStaging(handle, physicalDevice, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, indexData);

    UploadCommands upload{handle};
    const VkCommandPoolCreateInfo poolInfo{
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
        .queueFamilyIndex = device.graphicsQueueFamilyIndex(),
    };
    VkCommandPool pool;
    checkVkResult(vkCreateCommandPool(handle, &poolInfo, nullptr, &pool), "vkCreateCommandPool(geometry)");
    upload.pool = pool;
    const VkCommandBufferAllocateInfo allocate{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1,
    };
    VkCommandBuffer commands;
    checkVkResult(vkAllocateCommandBuffers(handle, &allocate, &commands), "vkAllocateCommandBuffers(geometry)");
    const VkCommandBufferBeginInfo begin{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    checkVkResult(vkBeginCommandBuffer(commands, &begin), "vkBeginCommandBuffer(geometry)");
    const VkBufferCopy vertexCopy{.size = vertexData.size_bytes()};
    const VkBufferCopy indexCopy{.size = indexData.size_bytes()};
    vkCmdCopyBuffer(commands, vertexStaging.handle(), vertices_.handle, 1, &vertexCopy);
    vkCmdCopyBuffer(commands, indexStaging.handle(), indices_.handle, 1, &indexCopy);

    // 同一图形队列上的后续 draw 可以读取这两次传输写入的数据。
    const VkMemoryBarrier2 barrier{
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
        .srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT, .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
        .dstStageMask = VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT,
        .dstAccessMask = VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_2_INDEX_READ_BIT,
    };
    const VkDependencyInfo dependency{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .memoryBarrierCount = 1, .pMemoryBarriers = &barrier};
    vkCmdPipelineBarrier2(commands, &dependency);
    checkVkResult(vkEndCommandBuffer(commands), "vkEndCommandBuffer(geometry)");

    const VkFenceCreateInfo fenceInfo{.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkFence finished;
    checkVkResult(vkCreateFence(handle, &fenceInfo, nullptr, &finished), "vkCreateFence(geometry)");
    upload.finished = finished;
    const VkCommandBufferSubmitInfo commandInfo{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
        .commandBuffer = commands};
    const VkSubmitInfo2 submit{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
        .commandBufferInfoCount = 1, .pCommandBufferInfos = &commandInfo};
    checkVkResult(vkQueueSubmit2(device.graphicsQueue(), 1, &submit, finished), "vkQueueSubmit2(geometry)");
    checkVkResult(vkWaitForFences(handle, 1, &finished, VK_TRUE, std::numeric_limits<std::uint64_t>::max()),
                  "vkWaitForFences(geometry)");
}

} // namespace dd_vulkan
