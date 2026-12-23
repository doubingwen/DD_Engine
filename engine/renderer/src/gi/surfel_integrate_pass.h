#pragma once

#include "surfel_compute_bindings.h"

namespace dd_renderer {
class SurfelPool;
struct SurfelGrid;
struct SurfelRayOutput;

/// 将本盘当前采样与邻盘上一帧的滤波光照混合，再为每个活跃圆盘更新一次 MSME 历史。
class SurfelIntegratePass {
public:
    SurfelIntegratePass(VkDevice device, VkPhysicalDevice physicalDevice, VkDescriptorSetLayout cameraLayout,
                        std::uint32_t frameCount);
    ~SurfelIntegratePass();
    SurfelIntegratePass(const SurfelIntegratePass&) = delete;
    SurfelIntegratePass& operator=(const SurfelIntegratePass&) = delete;

    void record(VkCommandBuffer commands, std::size_t frameIndex, VkDescriptorSet cameraSet,
                const SurfelPool& pool, const SurfelGrid& grid, const SurfelRayOutput& rays, bool sharingEnabled);

private:
    VkDevice device_;
    SurfelComputeBindings bindings_;
    VkPipeline pipeline_;
};
} // namespace dd_renderer
