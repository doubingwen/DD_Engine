#include "dd/renderer/model.h"
#include "dd/renderer/model_data.h"

#include <algorithm>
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
    : materials_(data.materials), primitives_(data.primitives), vertexCount_(data.vertices.size()),
      indexCount_(drawIndexCount(data.indices.size())),
      vertexBuffer_(device.handle(), physicalDevice, std::as_bytes(std::span{data.vertices})),
      indexBuffer_(device.handle(), physicalDevice, VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                   std::as_bytes(std::span{data.indices})) {
    for (std::size_t axis = 0; axis < boundsMin_.size(); ++axis) {
        const auto [lo, hi] = std::minmax_element(data.vertices.begin(), data.vertices.end(),
            [axis](const ModelVertex& a, const ModelVertex& b) { return a.position[axis] < b.position[axis]; });
        if (lo != data.vertices.end()) {
            boundsMin_[axis] = lo->position[axis];
            boundsMax_[axis] = hi->position[axis];
        }
    }
    for (const auto& part : primitives_) {
        if (part.materialIndex >= materials_.size() || part.firstIndex > indexCount_ ||
            part.indexCount > indexCount_ - part.firstIndex)
            throw std::runtime_error("Invalid model primitive");
    }
    // 软管和木架等部件可以引用同一套图像，只上传一次。
    for (auto it = materials_.begin(); it != materials_.end(); ++it) {
        const auto existing = std::find(materials_.begin(), it, *it);
        if (existing == it) textures_.push_back(std::make_shared<ModelTexture>(device, physicalDevice, *it));
        else textures_.push_back(textures_.at(existing - materials_.begin()));
    }
}

VkBuffer Model::vertexBuffer() const noexcept { return vertexBuffer_.handle(); }
VkBuffer Model::indexBuffer() const noexcept { return indexBuffer_.handle(); }
std::size_t Model::vertexCount() const noexcept { return vertexCount_; }
std::uint32_t Model::indexCount() const noexcept { return indexCount_; }

} // namespace dd_renderer
