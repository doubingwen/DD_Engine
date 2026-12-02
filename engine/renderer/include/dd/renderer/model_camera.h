#pragma once

#include <array>

namespace dd_renderer {

// 列主序 4×4 矩阵，每四个 float 对应 GLSL mat4 的一列。
using Matrix4 = std::array<float, 16>;

/// 透视相机绕自身位置转向，沿当前视线和横向移动，位置以模型半径为单位。
class ModelCamera {
public:
    ModelCamera() noexcept;

    void look(float deltaX, float deltaY) noexcept;
    void move(float right, float ahead, float deltaSeconds) noexcept;
    [[nodiscard]] const std::array<float, 3>& position() const noexcept { return position_; }
    [[nodiscard]] std::array<float, 3> forward() const noexcept;
    [[nodiscard]] Matrix4 viewMatrix() const noexcept;
    [[nodiscard]] static Matrix4 projectionMatrix(float aspect) noexcept;

private:
    [[nodiscard]] std::array<float, 3> rightDirection() const noexcept;
    std::array<float, 3> position_{};
    float yaw_;
    float pitch_;
};

} // namespace dd_renderer
