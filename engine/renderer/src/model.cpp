#include "dd/renderer/model.h"
#include "dd/renderer/model_data.h"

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
    : material_(data.material), vertexCount_(data.vertices.size()),
      indexCount_(drawIndexCount(data.indices.size())),
      vertexBuffer_(device.handle(), physicalDevice, std::as_bytes(std::span{data.vertices})),
      indexBuffer_(device.handle(), physicalDevice, VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                   std::as_bytes(std::span{data.indices})),
      texture_(device, physicalDevice, material_.diffuseTexturePath) {
}

VkBuffer Model::vertexBuffer() const noexcept { return vertexBuffer_.handle(); }
VkBuffer Model::indexBuffer() const noexcept { return indexBuffer_.handle(); }
std::size_t Model::vertexCount() const noexcept { return vertexCount_; }
std::uint32_t Model::indexCount() const noexcept { return indexCount_; }
const Material& Model::material() const noexcept { return material_; }
const ModelTexture& Model::texture() const noexcept { return texture_; }

} // namespace dd_renderer
