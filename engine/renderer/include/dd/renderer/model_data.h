#pragma once

#include "dd/renderer/model.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <vector>

namespace dd_renderer {

/// 保存从 OBJ 读入的顶点、索引、材质，以及相机取景用的模型中心和半径。
struct ModelData {
    std::vector<ModelVertex> vertices;
    std::vector<std::uint32_t> indices;
    Material material;
    std::array<float, 3> center{};
    float radius{};
};

ModelData loadObj(const std::filesystem::path& path);

} // namespace dd_renderer
