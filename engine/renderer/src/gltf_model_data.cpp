#include "dd/renderer/model_data.h"

#define CGLTF_IMPLEMENTATION
#include <cgltf.h>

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
                     const std::array<float, 16>& world) {
    const auto* positions = cgltf_find_accessor(&primitive, cgltf_attribute_type_position, 0);
    const auto* uvs = cgltf_find_accessor(&primitive, cgltf_attribute_type_texcoord, 0);
    if (primitive.type != cgltf_primitive_type_triangles || !positions || !uvs || !primitive.material)
        throw std::runtime_error("Expected textured glTF triangles with positions and UVs");
    const auto indexCount = primitive.indices ? primitive.indices->count : positions->count;
    constexpr auto limit = std::numeric_limits<std::uint32_t>::max();
    if (positions->count > limit - model.vertices.size() || indexCount > limit - model.indices.size())
        throw std::runtime_error("glTF mesh exceeds 32-bit drawing limits");
    const auto baseVertex = static_cast<std::uint32_t>(model.vertices.size());
    for (std::size_t i = 0; i < positions->count; ++i) {
        float p[3];
        ModelVertex vertex{};
        if (!cgltf_accessor_read_float(positions, i, p, 3) || !cgltf_accessor_read_float(uvs, i, vertex.uv, 2))
            throw std::runtime_error("Could not read glTF position or UV");
        // 保留节点层级的世界变换，再将 glTF 的 (X,Y,Z) 旋转为引擎的 (Z,X,Y)。
        const auto worldComponent = [&](std::size_t axis) {
            return world[axis] * p[0] + world[4 + axis] * p[1] + world[8 + axis] * p[2] + world[12 + axis];
        };
        vertex.position[0] = worldComponent(2);
        vertex.position[1] = worldComponent(0);
        vertex.position[2] = worldComponent(1);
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
        std::array<float, 16> world;
        cgltf_node_transform_world(&node, world.data());
        for (std::size_t i = 0; i < node.mesh->primitives_count; ++i)
            appendPrimitive(model, asset, node.mesh->primitives[i], world);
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
