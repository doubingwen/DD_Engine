#pragma once

#include "dd/vulkan/device_local_buffer.h"
#include "surfel_compute_bindings.h"

namespace dd_renderer {
class SurfelPool;
/*
          上一帧 Generate
                 │
          写入 recycleInfo
                 │
                 ▼
        UpdatePrepare.comp
         ├── 备份 alive
         ├── 保存 previousCount
         ├── 计算 freeCount
         └── 清零 aliveCount
                 │
                 ▼
          Update.comp
         ├── 获取圆盘ID
         ├── 读取生命周期
         ├── 更新剩余寿命
         ├── 判断是否回收
         └── 清空状态标记
                 │
   ┌──────┴──────┐
   ▼                          ▼
   存活                       回收
   │                          │
  alive                        dead
*/
/// 在建表前更新圆盘寿命，回收失效 ID，并将存活的 ID 连续写回 alive。
class SurfelUpdatePass {
public:
    SurfelUpdatePass(VkDevice device, VkPhysicalDevice physicalDevice,
                     VkDescriptorSetLayout cameraLayout, uint32_t frameCount);
    ~SurfelUpdatePass();
    SurfelUpdatePass(const SurfelUpdatePass&) = delete;
    SurfelUpdatePass& operator=(const SurfelUpdatePass&) = delete;

    void record(VkCommandBuffer commands, std::size_t frameIndex, VkDescriptorSet cameraSet, const SurfelPool& pool);

private:
    VkDevice device_;
    SurfelComputeBindings bindings_;
    // 保存更新前的活跃数量、空闲栈写入游标和活跃 ID，不复制圆盘本体。
    dd_vulkan::DeviceLocalBuffer snapshot_;
    VkPipeline prepareUpdate_{};
    VkPipeline update_{};
};

} // namespace dd_renderer
