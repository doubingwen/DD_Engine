#pragma once

#include "dd/renderer/local_light.h"
#include "dd/renderer/model.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <vector>
#include <optional>
#include <glm/vec3.hpp>

namespace dd_renderer {

struct CameraPose {
    glm::vec3 position;
    glm::vec3 forward;
};

/// 加载到 CPU 的模型几何、按材质划分的绘制范围和取景边界。
struct ModelData {
    std::vector<ModelVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<Material> materials;
    std::vector<ModelPrimitive> primitives;
    std::array<float, 3> center{};
    float radius{};
    std::optional<CameraPose> camera;
    std::array<float, 3> boundsMin{};
    std::array<float, 3> boundsMax{};
    // glTF 场景中每个挂有点光源或聚光灯的节点对应一个实例，已应用节点层级变换。
    std::vector<LocalLight> localLights;
    /// 顶点位置确定后，统一计算模型空间的包围盒、中心和包围球半径。
    void updateBounds();
};

ModelData loadModel(const std::filesystem::path& path);
ModelData loadObj(const std::filesystem::path& path);
/// 加载静态 glTF/GLB 三角网格、首个相机位姿和局部光源，转换到引擎的 Z 向上坐标系。
ModelData loadGltf(const std::filesystem::path& path);

} // namespace dd_renderer
