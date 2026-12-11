#include "dd/renderer/gi/surfel_pool.h"
#include "dd/vulkan/upload_buffer.h"

#include <numeric>
#include <span>
#include <vector>

namespace dd_renderer {
namespace {

// Transfer Dst 用于初始化，Storage 用于着色器读写，Transfer Src 用于读回检查。
constexpr VkBufferUsageFlags poolUsage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
    VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;

} // namespace

SurfelPool::SurfelPool(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice)
    : aliveCount(device.handle(), physicalDevice, sizeof(std::uint32_t), poolUsage),
      surfels(device.handle(), physicalDevice, capacity * sizeof(Surfel), poolUsage),
      alive(device.handle(), physicalDevice, capacity * sizeof(std::uint32_t), poolUsage),
      dead(device.handle(), physicalDevice, capacity * sizeof(std::uint32_t), poolUsage),
      recycleInfo(device.handle(), physicalDevice, capacity * sizeof(SurfelRecycleInfo), poolUsage) {
    std::vector<std::uint32_t> ids(capacity);
	//生成0-ids 的连续整数序列
    std::iota(ids.begin(), ids.end(), 0u);
    const auto idBytes = std::as_bytes(std::span{ids});

    const dd_vulkan::UploadBuffer staging(device.handle(), physicalDevice, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, idBytes);
    //需要清零缓冲
    const VkBuffer buffersToClear[] = {aliveCount.handle(), surfels.handle(), alive.handle(), recycleInfo.handle()};
    const dd_vulkan::BufferUpload uploads[] = {{staging.handle(), dead.handle(), idBytes.size_bytes()}};
    dd_vulkan::initializeDeviceLocalBuffers(device, buffersToClear, uploads);
}

} // namespace dd_renderer
