#pragma once

#include <vulkan/vulkan.h>
#include <cstddef>
#include <memory>
#include <span>
#include <vector>

namespace dd_vulkan { class Device; }

namespace dd_renderer {
class Scene;
class Model;
struct SceneObject;

/// 每个模型共享一份三角形 BLAS，场景 TLAS 记录各个物体的世界变换。
class SurfelAccelerationStructure {
public:
    SurfelAccelerationStructure(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice, const Scene& scene);
    ~SurfelAccelerationStructure();
    SurfelAccelerationStructure(const SurfelAccelerationStructure&) = delete;
    SurfelAccelerationStructure& operator=(const SurfelAccelerationStructure&) = delete;

    /// 没有参与遮挡的三角形时返回空句柄。
    [[nodiscard]] VkAccelerationStructureKHR handle() const noexcept;
    [[nodiscard]] bool matches(const Scene& scene) const noexcept;

    /// 与 BLAS 中实际登记的部件一一对应。实例的 customIndex 指向模型的首个部件。
    struct Geometry {
        VkDeviceAddress vertices;
        VkDeviceAddress indices;
        const Model* model;
        std::size_t materialIndex;
    };
    [[nodiscard]] std::span<const Geometry> geometries() const noexcept { return geometries_; }

private:
    /*
    Scene           → TLAS
    SceneObject     → Instance
    Model           → BLAS
    */
    struct Structure;
    std::vector<SceneObject> objects_;
    std::vector<Geometry> geometries_;
    std::vector<std::unique_ptr<Structure>> bottomLevels_;
    std::unique_ptr<Structure> topLevel_;
};

} // namespace dd_renderer
