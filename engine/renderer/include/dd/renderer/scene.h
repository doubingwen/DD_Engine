#pragma once

#include "dd/renderer/directional_light.h"
#include "dd/renderer/gi/surfel_pool.h"
#include "dd/renderer/local_light.h"
#include "dd/renderer/model.h"
#include "dd/renderer/model_camera.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <vector>

namespace dd_renderer {

/// 一个场景物体持有自己的世界变换 M，模型资源可以与其他物体共享。
struct SceneObject {
    std::shared_ptr<const Model> model;
    Matrix4 modelMatrix;
};

/// 持有场景中的物体、活动相机、光源、环境照明设置和可选的 Surfel 池。
class Scene {
public:
    Scene() = default;
    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;

    std::size_t addObject(std::shared_ptr<const Model> model, const Matrix4& modelMatrix);
    void setObjectTransform(std::size_t objectIndex, const Matrix4& modelMatrix);
    [[nodiscard]] std::span<const SceneObject> objects() const noexcept;
    /// 增加物体或改变世界变换时递增。相机移动不影响场景加速结构。
    [[nodiscard]] std::uint64_t geometryRevision() const noexcept { return geometryRevision_; }
    void createSurfelPool(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice);
    /// 返回场景持有的池；尚未创建时返回 nullptr。
    [[nodiscard]] const SurfelPool* surfelPool() const noexcept;
    [[nodiscard]] ModelCamera& activeCamera() noexcept;
    [[nodiscard]] const ModelCamera& activeCamera() const noexcept;
    [[nodiscard]] DirectionalLight& directionalLight() noexcept;
    [[nodiscard]] const DirectionalLight& directionalLight() const noexcept;
    /// 点光和聚光使用世界空间。追加、清空时递增版本，通知渲染器刷新光照历史。
    static constexpr std::size_t maxLocalLights = 128;
    void addLocalLight(const LocalLight& light);
    void clearLocalLights() noexcept;
    [[nodiscard]] std::span<const LocalLight> localLights() const noexcept { return localLights_; }
    [[nodiscard]] std::uint64_t localLightRevision() const noexcept { return localLightRevision_; }
    /// 2:1 经纬度 HDR 环境图，空路径表示无环境。强度在线性空间缩放天空辐亮度。
    void setEnvironmentMap(const std::filesystem::path& path);
    [[nodiscard]] const std::filesystem::path& environmentMap() const noexcept;
    void setEnvironmentIntensity(float intensity);
    [[nodiscard]] float environmentIntensity() const noexcept;

private:
    std::vector<SceneObject> objects_;
    std::uint64_t geometryRevision_ = 0;
    std::unique_ptr<SurfelPool> surfelPool_;
    ModelCamera camera_;
    DirectionalLight directionalLight_;
    std::vector<LocalLight> localLights_;
    std::uint64_t localLightRevision_ = 0;
    std::filesystem::path environmentMap_;
    float environmentIntensity_ = 1.0f;
};

} // namespace dd_renderer
