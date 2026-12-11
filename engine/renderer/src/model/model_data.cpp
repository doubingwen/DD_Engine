#include "dd/renderer/model_data.h"

#define TINYOBJLOADER_IMPLEMENTATION
#include <tiny_obj_loader.h>

#include <algorithm>
#include <cmath>
#include <cctype>
#include <limits>
#include <map>
#include <stdexcept>

namespace dd_renderer {

ModelData loadModel(const std::filesystem::path& path) {
    auto extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (extension == ".obj") return loadObj(path);
    if (extension == ".gltf" || extension == ".glb") return loadGltf(path);
    throw std::runtime_error("Unsupported model format: " + path.string());
}

ModelData loadObj(const std::filesystem::path& path) {
    tinyobj::ObjReader reader;
    if (!reader.ParseFromFile(path.string())) {
        throw std::runtime_error("Could not read OBJ " + path.string() + ": " + reader.Error());
    }
    const auto& attributes = reader.GetAttrib();
    const auto& materials = reader.GetMaterials();
    ModelData model;
    auto& material = model.materials.emplace_back();
    material.parameters.metallic = 0.0f;
    std::map<std::pair<int, int>, std::uint32_t> vertexIndices;
    for (const auto& shape : reader.GetShapes()) {
        for (const int id : shape.mesh.material_ids) {
            if (id < 0 || static_cast<std::size_t>(id) >= materials.size() || materials[id].diffuse_texname.empty()) {
                throw std::runtime_error("OBJ requires a diffuse texture: " + path.string());
            }
            const auto texture = path.parent_path() / materials[id].diffuse_texname;
            if (!material.diffuse.path.empty() && texture != material.diffuse.path) {
                throw std::runtime_error("This renderer supports a single diffuse texture");
            }
            material.diffuse.path = texture;
        }
        for (const auto& corner : shape.mesh.indices) {
            const int pos = corner.vertex_index;
            const int uv = corner.texcoord_index;
            if (pos < 0 || static_cast<std::size_t>(pos) >= attributes.vertices.size() / 3 ||
                uv < 0 || static_cast<std::size_t>(uv) >= attributes.texcoords.size() / 2) {
                throw std::runtime_error("Missing or invalid OBJ position/UV index");
            }
            const auto [it, added] = vertexIndices.try_emplace({pos, uv}, static_cast<std::uint32_t>(model.vertices.size()));
            if (added) {
                const auto* p = &attributes.vertices[static_cast<std::size_t>(pos) * 3];
                const auto* t = &attributes.texcoords[static_cast<std::size_t>(uv) * 2];
                // OBJ 的 V 从下往上，PNG 解码后首行在顶部。
                model.vertices.push_back({{p[0], p[1], p[2]}, {t[0], 1.0f - t[1]}});
            }
            model.indices.push_back(it->second);
        }
    }
    if (model.vertices.empty() || material.diffuse.path.empty() ||
        model.indices.size() > std::numeric_limits<std::uint32_t>::max()) {
        throw std::runtime_error("Invalid textured OBJ mesh: " + path.string());
    }
    model.primitives.push_back({0, static_cast<std::uint32_t>(model.indices.size()), 0});
    model.updateBounds();
    return model;
}

void ModelData::updateBounds() {
    if (vertices.empty()) throw std::runtime_error("Model has no vertices");
    boundsMin = boundsMax = std::to_array(vertices.front().position);
    for (const auto& vertex : vertices) {
        for (std::size_t axis = 0; axis < boundsMin.size(); ++axis) {
            boundsMin[axis] = std::min(boundsMin[axis], vertex.position[axis]);
            boundsMax[axis] = std::max(boundsMax[axis], vertex.position[axis]);
        }
    }
    for (std::size_t axis = 0; axis < center.size(); ++axis) {
        center[axis] = (boundsMin[axis] + boundsMax[axis]) * 0.5f;
    }
    radius = 0;
    for (const auto& v : vertices) {
        radius = std::max(radius, std::hypot(v.position[0] - center[0],
            v.position[1] - center[1], v.position[2] - center[2]));
    }
    if (!(radius > 0)) {
        throw std::runtime_error("Degenerate mesh");
    }
}

} // namespace dd_renderer
