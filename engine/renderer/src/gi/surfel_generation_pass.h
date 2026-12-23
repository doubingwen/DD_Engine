#pragma once

#include "dd/vulkan/image.h"
#include "surfel_compute_bindings.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace dd_renderer {

struct SurfaceBindings;
struct SurfelGrid;
class SurfelPool;

// 主画面和 B 视图都需要 DiffuseBounce，显示模式由调用方决定。
enum class SurfelOutput { Coverage, SkyVisibility, DiffuseBounce };

/// 在同一次网格遍历中计算覆盖度和光照插值。开启共享时，新圆盘可继承生成位置的间接光。
class SurfelGenerationPass {
public:
    SurfelGenerationPass(VkDevice device, VkPhysicalDevice physicalDevice, VkDescriptorSetLayout cameraLayout,
                         std::uint32_t frameCount);
    ~SurfelGenerationPass();
    SurfelGenerationPass(const SurfelGenerationPass&) = delete;
    SurfelGenerationPass& operator=(const SurfelGenerationPass&) = delete;

    /// 返回半分辨率图，布局为 GENERAL。反弹光用 RGBA16F，其余用 R32F，缺光照样本记为 -1。
    const dd_vulkan::Image& record(VkCommandBuffer commands, std::size_t frameIndex, const SurfaceBindings& surface,
                                   VkDescriptorSet cameraSet, const SurfelPool& pool, const SurfelGrid& grid,
                                   SurfelOutput output, const VkDescriptorImageInfo& surfelDepth, bool sharingEnabled,
                                   VkBuffer sleepingRequests);

private:
    void release() noexcept;
    VkDevice device_;
    VkPhysicalDevice physicalDevice_;
    VkDescriptorSetLayout setLayout_{};
    VkDescriptorPool descriptorPool_{};
    VkPipelineLayout pipelineLayout_{};
    VkPipeline pipeline_{};
    VkPipeline bouncePipeline_{};
    // 屏幕补点完成后，第二次调度消费 Ray 登记的命中点。
    SurfelComputeBindings sleepingBindings_;
    VkPipeline sleepingPipeline_{};
    std::uint32_t generationFrame_ = 0; // 每次生成递增，独立于循环使用的帧槽编号。
    std::vector<VkDescriptorSet> sets_;
    struct ResultMap {
        std::unique_ptr<dd_vulkan::Image> image;
        VkFormat format{};
    };
    std::vector<ResultMap> resultMaps_;
};

} // namespace dd_renderer
