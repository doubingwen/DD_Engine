#include "dd/renderer/model_data.h"

#define CGLTF_IMPLEMENTATION
#include <cgltf.h>

#include <glm/gtc/type_ptr.hpp>
#include <glm/matrix.hpp>

#include <algorithm>
#include <limits>
#include <memory>
#include <stdexcept>

namespace dd_renderer {
namespace {

std::filesystem::path imagePath(const cgltf_texture_view& view, const std::filesystem::path& directory) {
    if (!view.texture) return {};
    const cgltf_image* image = view.texture->image;
    if (!image || !image->uri || view.texcoord != 0 || view.has_transform)
        throw std::runtime_error("Expected an external glTF image using TEXCOORD_0");
    std::string uri(image->uri);
    uri.resize(cgltf_decode_uri(uri.data()));
    return directory / uri;
}

Material readMaterial(const cgltf_material& source, const std::filesystem::path& directory) {
    const auto& pbr = source.pbr_metallic_roughness;
    Material material{
        imagePath(pbr.base_color_texture, directory),
        imagePath(source.normal_texture, directory),
        imagePath(pbr.metallic_roughness_texture, directory),
    };
    if (material.diffuseTexturePath.empty())
        throw std::runtime_error("Expected a glTF base color texture");
    const auto occlusion = imagePath(source.occlusion_texture, directory);
    if (!occlusion.empty() && occlusion != material.ormTexturePath)
        throw std::runtime_error("Separate glTF occlusion textures are not supported");
    return material;
}

void appendPrimitive(ModelData& model, const cgltf_data& asset, const cgltf_primitive& primitive,
                     const glm::mat4& transform) {
    const auto* positions = cgltf_find_accessor(&primitive, cgltf_attribute_type_position, 0);
    const auto* uvs = cgltf_find_accessor(&primitive, cgltf_attribute_type_texcoord, 0);
    const auto* normals = cgltf_find_accessor(&primitive, cgltf_attribute_type_normal, 0);
    const auto* tangents = cgltf_find_accessor(&primitive, cgltf_attribute_type_tangent, 0);
    if (primitive.type != cgltf_primitive_type_triangles || !positions || !uvs || !primitive.material)
        throw std::runtime_error("Expected textured glTF triangles with positions and UVs");
    const auto indexCount = primitive.indices ? primitive.indices->count : positions->count;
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
            !cgltf_accessor_read_float(uvs, i, vertex.uv, 2))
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
    model.primitives.push_back({static_cast<std::uint32_t>(model.indices.size()),
        static_cast<std::uint32_t>(indexCount), cgltf_material_index(&asset, primitive.material)});
    for (std::size_t i = 0; i < indexCount; ++i) {
        const auto index = primitive.indices ? cgltf_accessor_read_index(primitive.indices, i) : i;
        if (index >= positions->count) throw std::runtime_error("Invalid glTF triangle index");
        model.indices.push_back(baseVertex + static_cast<std::uint32_t>(index));
    }
}

void appendNode(ModelData& model, const cgltf_data& asset, const cgltf_node& node) {
    if (node.mesh) {
        glm::mat4 world{1.0f};
        cgltf_node_transform_world(&node, glm::value_ptr(world));
        // 将 glTF 的 (X, Y, Z) 转为引擎使用的 (Z, X, Y)。
        constexpr glm::mat4 yUpToZUp{
            {0, 1, 0, 0}, {0, 0, 1, 0}, {1, 0, 0, 0}, {0, 0, 0, 1},
        };
        const glm::mat4 transform = yUpToZUp * world;
        for (std::size_t i = 0; i < node.mesh->primitives_count; ++i)
            appendPrimitive(model, asset, node.mesh->primitives[i], transform);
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
