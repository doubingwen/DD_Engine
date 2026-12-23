#include "dd/renderer/model.h"
#include "dd/renderer/model_data.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/color_space.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <algorithm>
#include <cmath>
#include <iterator>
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

// 材质的发光系数可能覆盖整套灯具，实际只有灯泡在发光。用三角形内七个点估计贴图亮度。
float triangleLuminance(const ModelTexture::EmissiveTexels& image, const glm::vec3& rgbWeights,
                        const ModelVertex& a, const ModelVertex& b, const ModelVertex& c) {
    const float white = rgbWeights.r + rgbWeights.g + rgbWeights.b;
    if (!image.rgba) return white;
    constexpr glm::vec3 samples[] = {
        {1.f / 3, 1.f / 3, 1.f / 3},
        {0.7f, 0.15f, 0.15f}, {0.15f, 0.7f, 0.15f}, {0.15f, 0.15f, 0.7f},
        {0.1f, 0.45f, 0.45f}, {0.45f, 0.1f, 0.45f}, {0.45f, 0.45f, 0.1f}
    };
    float sum = 0.0f;
    for (const auto& w : samples) {
        const auto uv = glm::fract(glm::make_vec2(a.uv) * w.x + glm::make_vec2(b.uv) * w.y + glm::make_vec2(c.uv) * w.z);
        if (!std::isfinite(uv.x) || !std::isfinite(uv.y)) throw std::runtime_error("Invalid emissive texture UV");
        const auto x = std::min(static_cast<int>(uv.x * static_cast<float>(image.width)), image.width - 1);
        const auto y = std::min(static_cast<int>(uv.y * static_cast<float>(image.height)), image.height - 1);
        const auto* pixel = image.rgba.get() + 4 * (std::size_t(y) * image.width + x);
        const glm::vec3 srgb{pixel[0], pixel[1], pixel[2]};
        sum += glm::dot(rgbWeights, glm::convertSRGBToLinear(srgb / 255.0f));
    }
    // 代表点可能漏掉很小的发光区域。保留少量概率，真正的辐亮度由着色器在采样位置读取。
    return std::max(sum / static_cast<float>(std::size(samples)), white * 0.005f);
}

void collectEmissiveTriangles(const ModelData& data, const ModelPrimitive& part,
                              const ModelTexture::EmissiveTexels& image,
                              std::vector<Model::EmissiveTriangle>& triangles) {
    const auto& material = data.materials[part.materialIndex];
    const auto& emission = material.parameters.emission;
    const auto rgbWeights = glm::make_vec3(emission.data()) * glm::vec3{0.2126f, 0.7152f, 0.0722f};
    if (material.alphaMode == AlphaMode::Blend || !glm::any(glm::greaterThan(rgbWeights, glm::vec3{0}))) return;
    triangles.reserve(part.indexCount / 3);
    for (std::uint32_t i = 0; i < part.indexCount / 3; ++i) {
        const auto first = part.firstIndex + i * 3;
        const auto& a = data.vertices.at(data.indices[first]);
        const auto& b = data.vertices.at(data.indices[first + 1]);
        const auto& c = data.vertices.at(data.indices[first + 2]);
        const auto normal = (glm::make_vec3(a.normal) + glm::make_vec3(b.normal) + glm::make_vec3(c.normal)) / 3.0f;
        triangles.push_back({glm::make_vec3(a.position), glm::make_vec3(b.position), glm::make_vec3(c.position),
                            normal, triangleLuminance(image, rgbWeights, a, b, c)});
    }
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
    std::vector<ModelTexture::EmissiveTexels> emission(device.supportsRayMaterialTextures() ? materials_.size() : 0);
    textures_ = ModelTexture::createForModel(device, physicalDevice, materials_, emission);
    emissiveTriangles_.resize(primitives_.size());
    if (!emission.empty()) {
        for (std::size_t i = 0; i < primitives_.size(); ++i) {
            const auto& part = primitives_[i];
            collectEmissiveTriangles(data, part, emission[part.materialIndex], emissiveTriangles_[i]);
        }
    }
}

VkBuffer Model::vertexBuffer() const noexcept { return meshBuffers_.vertexBuffer(); }
VkBuffer Model::indexBuffer() const noexcept { return meshBuffers_.indexBuffer(); }
std::size_t Model::vertexCount() const noexcept { return vertexCount_; }
std::uint32_t Model::indexCount() const noexcept { return indexCount_; }

} // namespace dd_renderer
