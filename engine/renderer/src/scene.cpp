#include "dd/renderer/scene.h"

#include <stdexcept>
#include <utility>

namespace dd_renderer {

std::size_t Scene::addObject(std::shared_ptr<const Model> model, const Matrix4& modelMatrix) {
    if (!model) throw std::invalid_argument("A scene object requires a model");
    objects_.push_back({std::move(model), modelMatrix});
    return objects_.size() - 1;
}

void Scene::setObjectTransform(std::size_t objectIndex, const Matrix4& modelMatrix) {
    objects_.at(objectIndex).modelMatrix = modelMatrix;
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

} // namespace dd_renderer
