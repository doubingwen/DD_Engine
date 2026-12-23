#include "surfel_update_pass.h"
#include "dd/renderer/gi/surfel_pool.h"
#include "surfel_grid_config.h"

namespace dd_renderer {
namespace {
constexpr uint32_t prepareCode[] = {
#include "surfel_update_prepare.comp.inc"
};
constexpr uint32_t updateCode[] = {
#include "surfel_update.comp.inc"
};
} // namespace

SurfelUpdatePass::SurfelUpdatePass(VkDevice device, VkPhysicalDevice physicalDevice,
                                   VkDescriptorSetLayout cameraLayout, uint32_t frameCount)
    : device_(device), bindings_(device, physicalDevice, cameraLayout, frameCount, 6, sizeof(uint32_t)),
      snapshot_(device, physicalDevice, (2 + SurfelPool::capacity) * sizeof(uint32_t), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT) {
    prepareUpdate_ = bindings_.makePipeline(prepareCode);
    try {
        update_ = bindings_.makePipeline(updateCode);
    } catch (...) {
        vkDestroyPipeline(device_, prepareUpdate_, nullptr);
        throw;
    }
}

SurfelUpdatePass::~SurfelUpdatePass() {
    vkDestroyPipeline(device_, update_, nullptr);
    vkDestroyPipeline(device_, prepareUpdate_, nullptr);
}

void SurfelUpdatePass::record(VkCommandBuffer commands, std::size_t frameIndex,
                              VkDescriptorSet cameraSet, const SurfelPool& pool, SleepingMode sleepingMode) {
    // 前五个绑定与 Generate 一致，binding 5 是本 Pass 的临时缓冲。
    const VkBuffer handles[] = {pool.aliveCount.handle(), pool.surfels.handle(), pool.alive.handle(),
                                pool.dead.handle(), pool.recycleInfo.handle(), snapshot_.handle()};
    bindings_.bind(commands, frameIndex, cameraSet, handles);

    constexpr auto compute = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    constexpr auto write = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
    constexpr auto access = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | write;
    constexpr uint32_t groups = (SurfelPool::capacity + surfelGridGroupSize - 1) / surfelGridGroupSize;

    // 两个帧槽共用一个池，先等上一帧生成、标记以及可能的读回结束。
    surfelBarrier(commands, compute | VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                  write | VK_ACCESS_2_TRANSFER_WRITE_BIT, compute, access);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, prepareUpdate_);
    vkCmdDispatch(commands, groups, 1, 1);
    surfelBarrier(commands, compute, write, compute, access);

    // 所有线程读旧名单，分别写入 alive 和 dead。建表只会读到整理后的名单。
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, update_);
    vkCmdPushConstants(commands, bindings_.layout(), VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(sleepingMode), &sleepingMode);
    vkCmdDispatch(commands, groups, 1, 1);
    surfelBarrier(commands, compute, write, compute | VK_PIPELINE_STAGE_2_COPY_BIT,
                  access | VK_ACCESS_2_TRANSFER_READ_BIT);
}

} // namespace dd_renderer
