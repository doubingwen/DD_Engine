#include "surfel_grid_build_pass.h"
#include "dd/renderer/gi/surfel_pool.h"
#include "surfel_grid_config.h"

namespace dd_renderer {
namespace {
constexpr uint32_t prepareCode[] = {
#include "surfel_grid_prepare.comp.inc"
};
constexpr uint32_t countCode[] = {
#include "surfel_grid_count.comp.inc"
};
constexpr uint32_t allocateCode[] = {
#include "surfel_grid_allocate.comp.inc"
};
constexpr uint32_t fillCode[] = {
#include "surfel_grid_fill.comp.inc"
};

// 中心区有 resolution 层，六个外区各有 layers 层，每层均为 resolution² 个格子。
static_assert(surfelGridResolution > 0 && surfelGridResolution % 2 == 0);
static_assert(surfelGridLayers > 0 && surfelGridGroupSize > 0);
constexpr uint32_t cellCount = surfelGridResolution * surfelGridResolution *
                               (surfelGridResolution + 6 * surfelGridLayers);
// 对应 surfel_grid_buffers.glsl 中两个全局计数器和每格的 {offset, count}。
constexpr VkDeviceSize cellInfoBytes = (2 + 2 * cellCount) * sizeof(uint32_t);
// 共享容量预算，单个圆盘可以引用超过 32 格。实际可用项数由着色器查询缓冲长度。
constexpr uint32_t referenceCapacity = SurfelPool::capacity * 32;

constexpr uint32_t groupCount(uint32_t itemCount) {
    //整数除法向上取整写法  按理应该是itemCount/64
    return (itemCount + surfelGridGroupSize - 1) / surfelGridGroupSize;
}

constexpr auto gridUsage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
constexpr auto compute = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
constexpr auto storageWrite = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
constexpr auto storageAccess = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | storageWrite;

} // namespace

SurfelGridBuildPass::SurfelGridBuildPass(VkDevice device, VkPhysicalDevice physicalDevice,
                                         VkDescriptorSetLayout cameraLayout, uint32_t frameCount)
    : cellInfo(device, physicalDevice, cellInfoBytes, gridUsage),
      cellToSurfel(device, physicalDevice, referenceCapacity * sizeof(uint32_t), gridUsage),
      device_(device), bindings_(device, physicalDevice, cameraLayout, frameCount, 5) {
    try {
        prepareGrid_ = bindings_.makePipeline(prepareCode);
        count_ = bindings_.makePipeline(countCode);
        allocate_ = bindings_.makePipeline(allocateCode);
        fill_ = bindings_.makePipeline(fillCode);
    } catch (...) {
        release();
        throw;
    }
}

SurfelGridBuildPass::~SurfelGridBuildPass() { release(); }

void SurfelGridBuildPass::release() noexcept {
    vkDestroyPipeline(device_, fill_, nullptr);
    vkDestroyPipeline(device_, allocate_, nullptr);
    vkDestroyPipeline(device_, count_, nullptr);
    vkDestroyPipeline(device_, prepareGrid_, nullptr);
}

SurfelGrid SurfelGridBuildPass::record(VkCommandBuffer commands, std::size_t frameIndex,
                                       VkDescriptorSet cameraSet, const SurfelPool& pool) {
    const VkBuffer handles[] = {pool.aliveCount.handle(), pool.alive.handle(), pool.surfels.handle(),
                                cellInfo.handle(), cellToSurfel.handle()};
    bindings_.bind(commands, frameIndex, cameraSet, handles);

    // 两个在途帧共享相机相对网格。等上一帧访问和可能的读回完成后，再重建网格。
    surfelBarrier(commands, compute | VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, storageWrite | VK_ACCESS_2_TRANSFER_WRITE_BIT,
                compute, storageAccess);

    // Prepare：每个线程清空一个格子，线程 0 同时重置全局计数器。
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, prepareGrid_);
    vkCmdDispatch(commands, groupCount(cellCount), 1, 1);
    surfelBarrier(commands, compute, storageWrite, compute, storageAccess);

    // Count：每个活跃圆盘为所覆盖的格子增加引用数。知道每个cell放多少个surfel和他们的id
    constexpr uint32_t surfelGroups = groupCount(SurfelPool::capacity);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, count_);
    vkCmdDispatch(commands, surfelGroups, 1, 1);
    surfelBarrier(commands, compute, storageWrite, compute, storageAccess);

    // Allocate：为每个非空格子预留连续的 ID 区间，并清零写入游标。
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, allocate_);
    vkCmdDispatch(commands, groupCount(cellCount), 1, 1);
    surfelBarrier(commands, compute, storageWrite, compute, storageAccess);

    //这边我们引入一个问题，到底是用时间换显存还是用显存换时间
	//上面拿到cellinfo 知道需要多少显存来存储cellToSurfel
    //我们提前申请最大cellToSurfel，随后用cellinfo 往里面填写数据，但这可能出现显存浪费
    //但是也可以再拿到cellinfo ，动态申请内存，但这多一个CPU与GPU交互


    // Fill：再次遍历圆盘，把 ID 写入对应格子的区间。
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, fill_);
    vkCmdDispatch(commands, surfelGroups, 1, 1);
    surfelBarrier(commands, compute, storageWrite,
                compute | VK_PIPELINE_STAGE_2_COPY_BIT, storageAccess | VK_ACCESS_2_TRANSFER_READ_BIT);
    return {cellInfo.handle(), cellToSurfel.handle()};
}
} // namespace dd_renderer
