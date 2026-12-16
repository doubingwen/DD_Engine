#pragma once

#include "surfel_acceleration_structure.h"
#include "dd/vulkan/device_local_buffer.h"

#include <array>
#include <cstdint>

namespace dd_renderer {

class DirectionalLight;

/// 在圆盘法线半球上采样。R/G 判断是否到达天空，主画面与 B 追踪漫反射路径。
class SurfelRayPass {
public:
    SurfelRayPass(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice, const Scene& scene);
    ~SurfelRayPass();
    SurfelRayPass(const SurfelRayPass&) = delete;
    SurfelRayPass& operator=(const SurfelRayPass&) = delete;

    [[nodiscard]] bool matches(const Scene& scene) const noexcept;
    [[nodiscard]] bool supportsBounce() const noexcept { return bouncePipeline_ || !acceleration_.handle(); }
    void resetHistory() noexcept { sampling_.traceFrame = 0; }
    void record(VkCommandBuffer commands, const DirectionalLight* bounceLight = nullptr,
                std::uint32_t bounceCount = 1);

private:
    void release() noexcept;
    VkDevice device_;
    SurfelAccelerationStructure acceleration_;
    std::unique_ptr<dd_vulkan::DeviceLocalBuffer> hitTable_;
    VkBuffer geometry_{};
    VkDescriptorSetLayout setLayout_{};
    VkDescriptorPool descriptorPool_{};
    VkDescriptorSet set_{};
    VkPipelineLayout layout_{};
    VkPipeline pipeline_{};
    VkPipeline bouncePipeline_{};
    // 与 surfel_ray.comp 的 push constants 对齐。光源或反弹次数改变时重新累积。
    struct Sampling {
        std::uint32_t traceFrame{};
        std::uint32_t bounceCount{}; // 0 表示只追踪天空可见度。
        alignas(16) std::array<float, 3> direction{};
        float intensity{};
        std::array<float, 3> color{};
    } sampling_;
    static_assert(offsetof(Sampling, bounceCount) == 4 && offsetof(Sampling, direction) == 16);
    static_assert(offsetof(Sampling, color) == 32 && sizeof(Sampling) == 48);
};

} // namespace dd_renderer
