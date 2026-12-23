#pragma once

#include <glm/vec3.hpp>

namespace dd_renderer {

/// 局部光源。点光源向四周发光，聚光灯沿 direction 照亮一个锥形区域。
struct LocalLight {
    glm::vec3 position{};                   // 导入时与模型顶点使用同一坐标系。
    glm::vec3 color{1.0f};                  // 线性 RGB。
    float intensity = 1.0f;                 // 发光强度，单位为坎德拉（cd）。
    float range = 0.0f;                     // 最大照射距离，0 表示不设截断距离。
    glm::vec3 direction{0.0f, 0.0f, -1.0f}; // 聚光灯的出射方向，单位向量。
    float innerConeAngle = 0.0f;            // 内锥半角（弧度），锥内不做角度衰减。
    float outerConeAngle = 0.0f;            // 外锥半角（弧度），0 表示点光源。
};

} // namespace dd_renderer
