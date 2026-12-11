#include "dd/renderer/model.h"
#include "dd/renderer/model_data.h"

#include <glm/common.hpp>
#include <limits>
#include <span>
#include <stdexcept>

namespace dd_renderer {
namespace {

std::uint32_t drawIndexCount(std::size_t count) {
    if (count > std::numeric_limits<std::uint32_t>::max()) {
        throw std::length_error("Model exceeds the index count supported by vkCmdDrawIndexed");
    }
    return static_cast<std::uint32_t>(count);
}

} // namespace

Model::Model(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice, const ModelData& data)
    : materials_(data.materials), primitives_(data.primitives),
      boundsMin_(data.boundsMin), boundsMax_(data.boundsMax), vertexCount_(data.vertices.size()),
      indexCount_(drawIndexCount(data.indices.size())),
      meshBuffers_(device, physicalDevice, std::as_bytes(std::span{data.vertices}), std::as_bytes(std::span{data.indices})) {
    for (auto& part : primitives_) {
        if (part.materialIndex >= materials_.size() || part.firstIndex > indexCount_ ||
            part.indexCount > indexCount_ - part.firstIndex)
            throw std::runtime_error("Invalid model primitive");
        if (materials_[part.materialIndex].alphaMode == AlphaMode::Blend && part.indexCount > 0) {
            glm::vec3 lo{std::numeric_limits<float>::max()};
            glm::vec3 hi{std::numeric_limits<float>::lowest()};
            for (auto index : std::span{data.indices}.subspan(part.firstIndex, part.indexCount)) {
                const auto& p = data.vertices.at(index).position;
                const glm::vec3 position{p[0], p[1], p[2]};
                lo = glm::min(lo, position);
                hi = glm::max(hi, position);
            }
            part.center = (lo + hi) * 0.5f;
        }
    }
    textures_ = ModelTexture::createForModel(device, physicalDevice, materials_);
}

VkBuffer Model::vertexBuffer() const noexcept { return meshBuffers_.vertexBuffer(); }
VkBuffer Model::indexBuffer() const noexcept { return meshBuffers_.indexBuffer(); }
std::size_t Model::vertexCount() const noexcept { return vertexCount_; }
std::uint32_t Model::indexCount() const noexcept { return indexCount_; }

} // namespace dd_renderer
