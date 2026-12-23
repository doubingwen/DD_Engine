#pragma once

#include <vulkan/vulkan.h>
#include <cstddef>
#include <cstdint>
#include <glm/vec3.hpp>
#include <memory>
#include <span>
#include <vector>

namespace dd_vulkan { class Device; }

namespace dd_renderer {
class Scene;
class Model;

/// 每个模型共享一份三角形 BLAS，场景 TLAS 记录各个物体的世界变换。
class SurfelAccelerationStructure {
public:
    SurfelAccelerationStructure(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice, const Scene& scene);
    ~SurfelAccelerationStructure();
    SurfelAccelerationStructure(const SurfelAccelerationStructure&) = delete;
    SurfelAccelerationStructure& operator=(const SurfelAccelerationStructure&) = delete;

    /// 没有参与遮挡的三角形时返回空句柄。
    [[nodiscard]] VkAccelerationStructureKHR handle() const noexcept;

    /// 与 BLAS 中实际登记的部件一一对应。实例的 customIndex 指向模型的首个部件。
    struct Geometry {
        VkDeviceAddress vertices;
        VkDeviceAddress indices;
        const Model* model;
        std::size_t materialIndex;
        // 同一 BLAS 的多个实例共享每单位面积的概率密度。反查取第一个实例即可。
        std::uint32_t firstEmitter = UINT32_MAX;
    };
    [[nodiscard]] std::span<const Geometry> geometries() const noexcept { return geometries_; }

    /// 与着色器的 std430 布局对应。直接采样读取世界坐标，纹理仍通过部件号和三角形号查询。
    struct alignas(16) EmissiveTriangle {
        glm::vec3 a;
        float areaPdf;
        glm::vec3 b;
        std::uint32_t partIndex; // 最高位为 1 时，翻转由世界空间绕序求出的面法线。
        glm::vec3 c;
        std::uint32_t triangle;
        float aliasProbability;
        std::uint32_t aliasIndex;
        std::uint32_t padding[2]{};
    };
    static_assert(offsetof(EmissiveTriangle, areaPdf) == 12 && offsetof(EmissiveTriangle, partIndex) == 28 &&
                  offsetof(EmissiveTriangle, triangle) == 44 && offsetof(EmissiveTriangle, aliasProbability) == 48 &&
                  offsetof(EmissiveTriangle, aliasIndex) == 52 && sizeof(EmissiveTriangle) == 64);
    [[nodiscard]] std::span<const EmissiveTriangle> emissiveTriangles() const noexcept { return emissiveTriangles_; }

private:
    /*
    Scene           → TLAS
    SceneObject     → Instance
    Model           → BLAS
    */
    struct Structure;
    std::vector<Geometry> geometries_;
    std::vector<EmissiveTriangle> emissiveTriangles_;
    std::vector<std::unique_ptr<Structure>> bottomLevels_;
    std::unique_ptr<Structure> topLevel_;
};

} // namespace dd_renderer
