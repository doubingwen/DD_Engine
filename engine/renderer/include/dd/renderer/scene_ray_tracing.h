#pragma once

#include <vulkan/vulkan.h>
#include <cstdint>
#include <memory>

namespace dd_vulkan { class Device; }

namespace dd_renderer {

class Scene;
class SurfelAccelerationStructure;

/// 场景的光追资源。局部光阴影和间接光按需构建并共享同一份 BLAS / TLAS。
class SceneRayTracing {
public:
    SceneRayTracing(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice, const Scene& scene);
    ~SceneRayTracing();

    [[nodiscard]] const dd_vulkan::Device& device() const noexcept { return device_; }
    [[nodiscard]] VkPhysicalDevice physicalDevice() const noexcept { return physicalDevice_; }
    [[nodiscard]] const Scene& scene() const noexcept { return scene_; }

    /// 设备不支持射线查询或场景没有参与遮挡的几何体时，返回空句柄。
    [[nodiscard]] VkAccelerationStructureKHR tlas();
    [[nodiscard]] const SurfelAccelerationStructure& acceleration();
    [[nodiscard]] std::uint64_t revision() const noexcept { return revision_; }

private:
    const dd_vulkan::Device& device_;
    VkPhysicalDevice physicalDevice_;
    const Scene& scene_;
    std::uint64_t revision_ = 0;
    std::unique_ptr<SurfelAccelerationStructure> acceleration_;
};

} // namespace dd_renderer
