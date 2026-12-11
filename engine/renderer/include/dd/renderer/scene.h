#pragma once

#include "dd/renderer/directional_light.h"
#include "dd/renderer/gi/surfel_pool.h"
#include "dd/renderer/model.h"
#include "dd/renderer/model_camera.h"

#include <memory>
#include <span>
#include <vector>

namespace dd_renderer {

/// 一个场景物体持有自己的世界变换 M，模型资源可以与其他物体共享。
struct SceneObject {
    std::shared_ptr<const Model> model;
    Matrix4 modelMatrix;
};

/// 持有场景中的物体、活动相机、方向光和可选的 Surfel 池。
class Scene {
public:
    Scene() = default;
    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;

    std::size_t addObject(std::shared_ptr<const Model> model, const Matrix4& modelMatrix);
    void setObjectTransform(std::size_t objectIndex, const Matrix4& modelMatrix);
    [[nodiscard]] std::span<const SceneObject> objects() const noexcept;
    void createSurfelPool(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice);
    /// 返回场景持有的池；尚未创建时返回 nullptr。
    [[nodiscard]] const SurfelPool* surfelPool() const noexcept;
    [[nodiscard]] ModelCamera& activeCamera() noexcept;
    [[nodiscard]] const ModelCamera& activeCamera() const noexcept;
    [[nodiscard]] DirectionalLight& directionalLight() noexcept;
    [[nodiscard]] const DirectionalLight& directionalLight() const noexcept;
    void setAmbientIntensity(float intensity) noexcept { ambientIntensity_ = intensity; }
    [[nodiscard]] float ambientIntensity() const noexcept { return ambientIntensity_; }

private:
    std::vector<SceneObject> objects_;
    std::unique_ptr<SurfelPool> surfelPool_;
    ModelCamera camera_;
    DirectionalLight directionalLight_;
    float ambientIntensity_ = 0.0f;
};

} // namespace dd_renderer
