#pragma once

#include "surfel_acceleration_structure.h"
#include "dd/vulkan/device_local_buffer.h"
#include "dd/vulkan/image.h"

#include <array>
#include <cstdint>

namespace dd_renderer {

class DirectionalLight;
struct LightBindings;
class SurfelPool;
struct SurfelGrid;

/// rayStep 之前只有轮盘赌失败时查缓存，maxStep 限制本帧实际发出的漫反射射线段数。
struct SurfelRaySteps {
    std::uint32_t rayStep;
    std::uint32_t maxStep;
    bool cacheEnabled;
    bool rouletteEnabled = true;
    bool guidingEnabled = false;
};

/// 追踪资源由 RayPass 持有。整合读取本帧结果，屏幕插值只需要方向深度图。
struct SurfelRayOutput {
    VkBuffer results{};
    VkDescriptorImageInfo depth{};
    std::uint32_t traceFrame{}; // 本次追踪使用的帧号。0 表示重置历史，不能沿用上一帧的光照。
    VkBuffer sleepingRequests{}; // 缓存未命中的稀疏表面。Generate 最后再写入圆盘池。
};

/// 在圆盘法线半球上采样。R/G 判断是否到达天空，主画面与 B 追踪漫反射路径。
class SurfelRayPass {
public:
    SurfelRayPass(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice, const SurfelPool& pool,
                  const SurfelAccelerationStructure& acceleration, VkDescriptorSetLayout cameraLayout,
                  VkDescriptorSetLayout lightLayout, const SurfelGrid& grid);
    ~SurfelRayPass();
    SurfelRayPass(const SurfelRayPass&) = delete;
    SurfelRayPass& operator=(const SurfelRayPass&) = delete;

    [[nodiscard]] bool matchesPool(const SurfelPool& pool) const noexcept;
    [[nodiscard]] bool supportsBounce() const noexcept { return bouncePipeline_ != VK_NULL_HANDLE; }
    [[nodiscard]] bool supportsBounceCache() const noexcept { return rayStats_ != nullptr; }
    [[nodiscard]] bool supportsRayGuiding() const noexcept { return guidedPipeline_ != VK_NULL_HANDLE; }
    void resetHistory() noexcept { sampling_.traceFrame = 0; }
    /// 漫反射返回逐盘采样结果和方向深度。天空查询直接更新可见度，返回空结果。
    SurfelRayOutput record(VkCommandBuffer commands, VkDescriptorSet cameraSet,
                           const LightBindings& lights,
                           const DirectionalLight* bounceLight = nullptr, SurfelRaySteps steps = {});

private:
    void release() noexcept;
    VkDevice device_;
    std::unique_ptr<dd_vulkan::DeviceLocalBuffer> hitTable_;
    // 世界空间灯面及其采样概率。场景没有自发光三角形时不分配。
    std::unique_ptr<dd_vulkan::DeviceLocalBuffer> emitters_;
    // 每个圆盘 ID 对应一个 uint。Allocate 写入主路径数，Ray 按 ID 直接读取。
    std::unique_ptr<dd_vulkan::DeviceLocalBuffer> rayBudget_;
    std::unique_ptr<dd_vulkan::DeviceLocalBuffer> rayResults_;
    // 每盘四个调试计数。缓存光照直接读 Surfel::indirectDiffuse，由后面的 Integrate 更新。
    std::unique_ptr<dd_vulkan::DeviceLocalBuffer> rayStats_;
    std::unique_ptr<dd_vulkan::DeviceLocalBuffer> sleepingRequests_;
    // 每个 ID 独占 4×4 份方向亮度和样本权重。只有本盘的追踪线程会读写。
    std::unique_ptr<dd_vulkan::DeviceLocalBuffer> guidingHistory_;
    // Ray 要同时读取邻盘的历史深度、更新本盘的深度，使用两层避免跨工作组读写冲突。
    std::unique_ptr<dd_vulkan::Image> depthAtlas_;
    VkSampler depthSampler_{};
    bool depthLayoutReady_ = false;
    VkBuffer geometry_{};
    VkDescriptorSetLayout setLayout_{};
    VkDescriptorPool descriptorPool_{};
    VkDescriptorSet set_{};
    VkPipelineLayout layout_{};
    VkPipeline pipeline_{};
    VkPipeline allocateRays_{};
    VkPipeline bouncePipeline_{};
    VkPipeline guidedPipeline_{};
    bool guidingEnabled_ = false;
    // 与 surfel_ray.comp 的 push constants 对齐。光源或反弹次数改变时重新累积。
    struct Sampling {
        std::uint32_t traceFrame{};
        std::uint32_t maxStep{}; // 0 表示只追踪天空可见度。
        std::uint32_t cacheEnabled{};
        std::uint32_t rayStep{};
        alignas(16) std::array<float, 3> direction{};
        float intensity{};
        std::array<float, 3> color{};
        std::uint32_t rouletteEnabled{};
        float environmentIntensity{};
        std::uint32_t emitterCount{};
        VkDeviceAddress emitters{};
    } sampling_;
    static_assert(offsetof(Sampling, maxStep) == 4 && offsetof(Sampling, cacheEnabled) == 8);
    static_assert(offsetof(Sampling, rayStep) == 12 && offsetof(Sampling, direction) == 16);
    static_assert(offsetof(Sampling, color) == 32 && offsetof(Sampling, rouletteEnabled) == 44);
    static_assert(offsetof(Sampling, environmentIntensity) == 48 && sizeof(Sampling) == 64);
    static_assert(offsetof(Sampling, emitterCount) == 52 && offsetof(Sampling, emitters) == 56);
};

} // namespace dd_renderer
