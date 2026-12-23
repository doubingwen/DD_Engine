#include "dd/renderer/scene.h"

#include <cmath>
#include <glm/geometric.hpp>
#include <numbers>
#include <stdexcept>
#include <utility>

namespace dd_renderer {

std::size_t Scene::addObject(std::shared_ptr<const Model> model, const Matrix4& modelMatrix) {
    if (!model) throw std::invalid_argument("A scene object requires a model");
    objects_.push_back({std::move(model), modelMatrix});
    ++geometryRevision_;
    return objects_.size() - 1;
}

void Scene::setObjectTransform(std::size_t objectIndex, const Matrix4& modelMatrix) {
    auto& transform = objects_.at(objectIndex).modelMatrix;
    if (transform == modelMatrix) return;
    transform = modelMatrix;
    ++geometryRevision_;
}

std::span<const SceneObject> Scene::objects() const noexcept { return objects_; }

void Scene::createSurfelPool(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice) {
    surfelPool_ = std::make_unique<SurfelPool>(device, physicalDevice);
}

const SurfelPool* Scene::surfelPool() const noexcept { return surfelPool_.get(); }

ModelCamera& Scene::activeCamera() noexcept { return camera_; }
const ModelCamera& Scene::activeCamera() const noexcept { return camera_; }

DirectionalLight& Scene::directionalLight() noexcept { return directionalLight_; }
const DirectionalLight& Scene::directionalLight() const noexcept { return directionalLight_; }

void Scene::addLocalLight(const LocalLight& light) {
    if (localLights_.size() >= maxLocalLights) throw std::length_error("Too many local lights (maximum 128)");
    for (int i = 0; i < 3; ++i) {
        if (!std::isfinite(light.position[i]) || !std::isfinite(light.color[i]) || light.color[i] < 0)
            throw std::invalid_argument("Invalid local light position or color");
    }
    if (!std::isfinite(light.intensity) || light.intensity < 0 ||
        !std::isfinite(light.range) || light.range < 0)
        throw std::invalid_argument("Invalid local light intensity or range");
    LocalLight normalized = light;
    if (light.outerConeAngle != 0.0f || light.innerConeAngle != 0.0f) {
        const float length = glm::length(light.direction);
        if (!(light.innerConeAngle >= 0 && light.innerConeAngle < light.outerConeAngle &&
              light.outerConeAngle <= std::numbers::pi_v<float> / 2) || !std::isfinite(length) || length <= 0)
            throw std::invalid_argument("Invalid spot light direction or cone angles");
        normalized.direction /= length;
    }
    localLights_.push_back(normalized);
    ++localLightRevision_;
}

void Scene::clearLocalLights() noexcept {
    if (localLights_.empty()) return;
    localLights_.clear();
    ++localLightRevision_;
}

void Scene::setEnvironmentMap(const std::filesystem::path& path) { environmentMap_ = path; }
const std::filesystem::path& Scene::environmentMap() const noexcept { return environmentMap_; }

void Scene::setEnvironmentIntensity(float intensity) {
    if (!std::isfinite(intensity) || intensity < 0.0f)
        throw std::invalid_argument("Environment intensity must be finite and nonnegative");
    environmentIntensity_ = intensity;
}

float Scene::environmentIntensity() const noexcept { return environmentIntensity_; }

} // namespace dd_renderer
