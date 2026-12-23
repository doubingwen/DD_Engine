#include "dd/renderer/model_data.h"

#define CGLTF_IMPLEMENTATION
#include <cgltf.h>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/matrix.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string_view>

namespace dd_renderer {
namespace {

TextureSource imageSource(const cgltf_texture_view& view, const std::filesystem::path& directory) {
    if (!view.texture) return {};
    const cgltf_image* image = view.texture->image;
    if (!image || view.texcoord != 0 || view.has_transform)
        throw std::runtime_error("Expected a glTF image using untransformed TEXCOORD_0");
    if (image->buffer_view) {
        const auto* bytes = cgltf_buffer_view_data(image->buffer_view);
        if (!bytes) throw std::runtime_error("Missing embedded glTF image data");
        return {{}, std::make_shared<std::vector<std::uint8_t>>(bytes, bytes + image->buffer_view->size)};
    }
    if (!image->uri || std::string_view(image->uri).starts_with("data:"))
        throw std::runtime_error("Expected an image file or an embedded GLB buffer view");
    std::string uri(image->uri);
    uri.resize(cgltf_decode_uri(uri.data()));
    return {directory / uri, {}};
}

Material readMaterial(const cgltf_material& source, const std::filesystem::path& directory) {
    const auto& pbr = source.pbr_metallic_roughness;
    Material material;
    if (source.alpha_mode == cgltf_alpha_mode_mask) material.alphaMode = AlphaMode::Mask;
    if (source.alpha_mode == cgltf_alpha_mode_blend) material.alphaMode = AlphaMode::Blend;
    material.doubleSided = source.double_sided != 0;
    material.diffuse = imageSource(pbr.base_color_texture, directory);
    material.normal = imageSource(source.normal_texture, directory);
    material.orm = imageSource(pbr.metallic_roughness_texture, directory);
    material.emissive = imageSource(source.emissive_texture, directory);
    material.parameters.alphaCutoff = source.alpha_mode == cgltf_alpha_mode_mask ? source.alpha_cutoff : 0.0f;
    if (source.has_pbr_metallic_roughness) {
        std::copy_n(pbr.base_color_factor, 4, material.parameters.baseColor.begin());
        material.parameters.roughness = pbr.roughness_factor;
        material.parameters.metallic = pbr.metallic_factor;
    }
    // 在加载时合并 KHR_materials_emissive_strength。GBuffer、透明绘制和 Surfel 命中表共用这份线性 RGB。
    const float strength = source.has_emissive_strength ? source.emissive_strength.emissive_strength : 1.0f;
    if (!std::isfinite(strength) || strength < 0.0f)
        throw std::runtime_error("Invalid glTF emissiveStrength");
    for (std::size_t channel = 0; channel < 3; ++channel)
        material.parameters.emission[channel] = source.emissive_factor[channel] * strength;
    if (source.occlusion_texture.texture && (!pbr.metallic_roughness_texture.texture ||
        source.occlusion_texture.texture->image != pbr.metallic_roughness_texture.texture->image))
        throw std::runtime_error("Separate glTF occlusion textures are not supported");
    return material;
}

void appendPrimitive(ModelData& model, const cgltf_data& asset, const cgltf_primitive& primitive,
                     const glm::mat4& transform) {
    const auto* positions = cgltf_find_accessor(&primitive, cgltf_attribute_type_position, 0);
    const auto* uvs = cgltf_find_accessor(&primitive, cgltf_attribute_type_texcoord, 0);
    const auto* normals = cgltf_find_accessor(&primitive, cgltf_attribute_type_normal, 0);
    const auto* tangents = cgltf_find_accessor(&primitive, cgltf_attribute_type_tangent, 0);
    if (primitive.type != cgltf_primitive_type_triangles || !positions)
        throw std::runtime_error("Expected glTF triangles with positions");
    const auto indexCount = primitive.indices ? primitive.indices->count : positions->count;
    if (indexCount % 3 != 0) throw std::runtime_error("Incomplete glTF triangle");
    constexpr auto limit = std::numeric_limits<std::uint32_t>::max();
    if (positions->count > limit - model.vertices.size() || indexCount > limit - model.indices.size())
        throw std::runtime_error("glTF mesh exceeds 32-bit drawing limits");
    const auto baseVertex = static_cast<std::uint32_t>(model.vertices.size());
    const glm::mat3 linear{transform};
    const float determinant = glm::determinant(linear);
    // 奇异变换保留几何；片段着色器可从三角形导数获取面法线。
    const glm::mat3 normalTransform = determinant != 0.0f
        ? glm::transpose(glm::inverse(linear)) : glm::mat3{0.0f};
    for (std::size_t i = 0; i < positions->count; ++i) {
        glm::vec3 position{0.0f};
        glm::vec3 normal{0.0f};
        glm::vec4 tangent{0.0f};
        ModelVertex vertex{};
        if (!cgltf_accessor_read_float(positions, i, glm::value_ptr(position), 3) ||
            (uvs && !cgltf_accessor_read_float(uvs, i, vertex.uv, 2)))
            throw std::runtime_error("Could not read glTF position or UV");
        if ((normals && !cgltf_accessor_read_float(normals, i, glm::value_ptr(normal), 3)) ||
            (tangents && !cgltf_accessor_read_float(tangents, i, glm::value_ptr(tangent), 4)))
            throw std::runtime_error("Could not read glTF normal or tangent");
        const glm::vec3 transformedPosition{transform * glm::vec4{position, 1.0f}};
        const glm::vec3 transformedNormal = normalTransform * normal;
        const glm::vec4 transformedTangent{linear * glm::vec3{tangent},
                                           determinant < 0.0f ? -tangent.w : tangent.w};
        std::copy_n(glm::value_ptr(transformedPosition), 3, vertex.position);
        std::copy_n(glm::value_ptr(transformedNormal), 3, vertex.normal);
        std::copy_n(glm::value_ptr(transformedTangent), 4, vertex.tangent);
        model.vertices.push_back(vertex);
    }
    if (!primitive.material && model.materials.size() == asset.materials_count)
        model.materials.emplace_back();
    model.primitives.push_back({static_cast<std::uint32_t>(model.indices.size()),
        static_cast<std::uint32_t>(indexCount), primitive.material ? cgltf_material_index(&asset, primitive.material) : asset.materials_count});
    for (std::size_t i = 0; i < indexCount; ++i) {
        const auto index = primitive.indices ? cgltf_accessor_read_index(primitive.indices, i) : i;
        if (index >= positions->count) throw std::runtime_error("Invalid glTF triangle index");
        model.indices.push_back(baseVertex + static_cast<std::uint32_t>(index));
    }
    // 节点变换已烘入顶点。镜像会反转绕序，交换两个索引恢复正面。
    if (determinant < 0.0f) {
        for (std::size_t i = model.primitives.back().firstIndex; i < model.indices.size(); i += 3)
            std::swap(model.indices[i + 1], model.indices[i + 2]);
    }
}

LocalLight readLocalLight(const cgltf_light& source, const glm::mat4& transform) {
    // KHR_lights_punctual 的位置取节点原点。缩放不改变发光强度、照射距离和锥角。
    LocalLight light;
    light.position = glm::vec3(transform[3]);
    light.color = glm::make_vec3(source.color);
    light.intensity = source.intensity;
    light.range = source.range;
    if (source.type == cgltf_light_type_spot) {
        // glTF 聚光灯沿节点的局部 -Z 轴出射，转换到模型空间后去掉方向向量的长度缩放。
        const glm::vec3 forward = -glm::vec3(transform[2]);
        const float length = glm::length(forward);
        if (!std::isfinite(length) || length == 0.0f)
            throw std::runtime_error("Invalid glTF spot light direction");
        light.direction = forward / length;
        light.innerConeAngle = source.spot_inner_cone_angle;
        light.outerConeAngle = source.spot_outer_cone_angle;
        if (!(light.innerConeAngle >= 0.0f && light.innerConeAngle < light.outerConeAngle &&
              light.outerConeAngle <= glm::half_pi<float>()))
            throw std::runtime_error("Invalid glTF spot light cone angles");
    }
    return light;
}

void appendNode(ModelData& model, const cgltf_data& asset, const cgltf_node& node) {
    // 场景已有独立的方向光，这里只导入点光源和聚光灯。灯光节点可以不带网格。
    const bool hasLocalLight = node.light &&
        (node.light->type == cgltf_light_type_point || node.light->type == cgltf_light_type_spot);
    if (node.mesh || hasLocalLight || (node.camera && !model.camera)) {
        glm::mat4 world{1.0f};
        cgltf_node_transform_world(&node, glm::value_ptr(world));
        // 将 glTF 的 (X, Y, Z) 转为引擎使用的 (Z, X, Y)。
        constexpr glm::mat4 yUpToZUp{
            {0, 1, 0, 0}, {0, 0, 1, 0}, {1, 0, 0, 0}, {0, 0, 0, 1},
        };
        const glm::mat4 transform = yUpToZUp * world;
        if (hasLocalLight) model.localLights.push_back(readLocalLight(*node.light, transform));
        if (node.camera && !model.camera) {
            const glm::vec3 forward = -glm::vec3(transform[2]);
            if (glm::dot(forward, forward) > 0.0f)
                model.camera = CameraPose{glm::vec3(transform[3]), glm::normalize(forward)};
        }
        if (node.mesh) {
            for (std::size_t i = 0; i < node.mesh->primitives_count; ++i)
                appendPrimitive(model, asset, node.mesh->primitives[i], transform);
        }
    }
    for (std::size_t i = 0; i < node.children_count; ++i) appendNode(model, asset, *node.children[i]);
}

} // namespace

ModelData loadGltf(const std::filesystem::path& path) {
    const auto filename = path.string();
    const cgltf_options options{};
    cgltf_data* raw = nullptr;
    if (cgltf_parse_file(&options, filename.c_str(), &raw) != cgltf_result_success)
        throw std::runtime_error("Could not parse glTF: " + filename);
    const std::unique_ptr<cgltf_data, decltype(&cgltf_free)> asset(raw, cgltf_free);
    if (cgltf_load_buffers(&options, asset.get(), filename.c_str()) != cgltf_result_success ||
        cgltf_validate(asset.get()) != cgltf_result_success || !asset->scenes_count)
        throw std::runtime_error("Could not load glTF geometry: " + filename);

    ModelData model;
    for (std::size_t i = 0; i < asset->materials_count; ++i)
        model.materials.push_back(readMaterial(asset->materials[i], path.parent_path()));
    const auto& scene = asset->scene ? *asset->scene : asset->scenes[0];
    for (std::size_t i = 0; i < scene.nodes_count; ++i) appendNode(model, *asset, *scene.nodes[i]);
    model.updateBounds();
    return model;
}

} // namespace dd_renderer
