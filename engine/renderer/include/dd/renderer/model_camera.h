#pragma once

#include <array>

namespace dd_renderer {

/// 透视相机绕自身位置转向，沿当前视线和横向移动，位置以模型半径为单位。
class ModelCamera {
public:
    ModelCamera() noexcept;

    void look(float deltaX, float deltaY) noexcept;
    void move(float right, float ahead, float deltaSeconds) noexcept;
    [[nodiscard]] const std::array<float, 3>& position() const noexcept { return position_; }
    [[nodiscard]] std::array<float, 3> forward() const noexcept;

private:
    std::array<float, 3> position_{};
    float yaw_;
    float pitch_;
};

} // namespace dd_renderer
