#include "surfel_integrate_pass.h"

#include "dd/renderer/gi/surfel_pool.h"
#include "surfel_grid_build_pass.h"
#include "surfel_ray_pass.h"
#include "surfel_grid_config.h"

namespace dd_renderer {
namespace {
struct IntegrationConstants {
    std::uint32_t sharingEnabled;
    std::uint32_t traceFrame;
};
constexpr std::uint32_t integrateCode[] = {
#include "surfel_integrate.comp.inc"
};
} // namespace

SurfelIntegratePass::SurfelIntegratePass(VkDevice device, VkPhysicalDevice physicalDevice,
                                         VkDescriptorSetLayout cameraLayout, std::uint32_t frameCount)
    : device_(device), bindings_(device, physicalDevice, cameraLayout, frameCount, 7, sizeof(IntegrationConstants), true),
      pipeline_(bindings_.makePipeline(integrateCode)) {}

SurfelIntegratePass::~SurfelIntegratePass() {
    vkDestroyPipeline(device_, pipeline_, nullptr);
}

void SurfelIntegratePass::record(VkCommandBuffer commands, std::size_t frameIndex, VkDescriptorSet cameraSet,
                                 const SurfelPool& pool, const SurfelGrid& grid, const SurfelRayOutput& rays,
                                 bool sharingEnabled) {
    // Ray 的屏障让所有工作组读到同一份快照。邻盘的上帧均值从 results 读，避免和本帧回写冲突。
    const VkBuffer handles[] = {pool.aliveCount.handle(), pool.alive.handle(), pool.surfels.handle(),
                                rays.results, grid.cellInfo, grid.cellToSurfel, pool.recycleInfo.handle()};
    bindings_.bind(commands, frameIndex, cameraSet, handles, &rays.depth);
    const IntegrationConstants constants{sharingEnabled ? 1u : 0u, rays.traceFrame};
    vkCmdPushConstants(commands, bindings_.layout(), VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(constants), &constants);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_);
    constexpr auto groups = (SurfelPool::capacity + surfelGridGroupSize - 1) / surfelGridGroupSize;
    vkCmdDispatch(commands, groups, 1, 1);

    // Generate 读取更新后的长期均值，下一帧的分档还要读取新的 MSME 统计量。
    constexpr auto compute = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    constexpr auto write = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
    surfelBarrier(commands, compute, write, compute | VK_PIPELINE_STAGE_2_COPY_BIT,
                  VK_ACCESS_2_SHADER_STORAGE_READ_BIT | write | VK_ACCESS_2_TRANSFER_READ_BIT);
}
} // namespace dd_renderer
