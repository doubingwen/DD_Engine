#pragma once

#include <array>

namespace dd_renderer {

/// 方向光以平行光线照射物体，保存世界空间中的传播方向、线性 RGB 颜色和强度。
class DirectionalLight {
public:
    DirectionalLight() = default;

    [[nodiscard]] const std::array<float, 3>& direction() const noexcept;
    [[nodiscard]] const std::array<float, 3>& color() const noexcept;
    [[nodiscard]] float intensity() const noexcept;

    // direction 指向光线前进的方向，传入有限的非零向量后会自动归一化。
    void setDirection(std::array<float, 3> direction);
    void setColor(std::array<float, 3> linearRgb);
    void setIntensity(float intensity);

private:
    std::array<float, 3> direction_{0.0f, 0.0f, -1.0f};
    std::array<float, 3> color_{1.0f, 1.0f, 1.0f};
    float intensity_ = 1.0f;
};

} // namespace dd_renderer
