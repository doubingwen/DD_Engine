#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <vector>

namespace dd_renderer {

/// 保存一个渲染顶点的三维位置和纹理坐标 UV。
struct ModelVertex {
    float position[3];
    float uv[2];
};

/// 保存从 OBJ 读入的顶点、索引、颜色贴图路径，以及相机取景用的模型中心和半径。
struct Model {
    std::vector<ModelVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::filesystem::path texturePath;
    std::array<float, 3> center{};
    float radius{};
};

Model loadObj(const std::filesystem::path& path);

} // namespace dd_renderer
