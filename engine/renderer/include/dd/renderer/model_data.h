#pragma once

#include "dd/renderer/model.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <vector>

namespace dd_renderer {

/// 复杂模型
////加载到 CPU 的模型几何、按材质划分的绘制范围和取景边界。
struct ModelData {
    std::vector<ModelVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<Material> materials;
    std::vector<ModelPrimitive> primitives;
    std::array<float, 3> center{};
    float radius{};
    void updateBounds();
};

ModelData loadObj(const std::filesystem::path& path);
/// 加载使用外部 PNG 贴图的静态 glTF 三角网格，转换到引擎的 Z 向上坐标系。
ModelData loadGltf(const std::filesystem::path& path);

} // namespace dd_renderer
