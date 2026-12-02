#include "dd/renderer/model_camera.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace dd_renderer {

ModelCamera::ModelCamera() noexcept
    : yaw_(-0.75f * std::numbers::pi_v<float>), pitch_(std::atan2(-1.55f, std::hypot(2.0f, 2.0f))) {
    const auto direction = forward();
    for (std::size_t i = 0; i < position_.size(); ++i) position_[i] = -3.0f * direction[i];
}

void ModelCamera::look(float deltaX, float deltaY) noexcept {
    constexpr float radiansPerPixel = 0.003f;
    constexpr float pitchLimit = 89.0f * std::numbers::pi_v<float> / 180.0f;
    yaw_ = std::remainder(yaw_ - deltaX * radiansPerPixel, 2.0f * std::numbers::pi_v<float>);
    pitch_ = std::clamp(pitch_ - deltaY * radiansPerPixel, -pitchLimit, pitchLimit);
}

std::array<float, 3> ModelCamera::forward() const noexcept {
    const float horizontal = std::cos(pitch_);
    return {horizontal * std::cos(yaw_), horizontal * std::sin(yaw_), std::sin(pitch_)};
}

void ModelCamera::move(float right, float ahead, float deltaSeconds) noexcept {
    const float length = std::hypot(right, ahead);
    if (length == 0.0f) return;

    constexpr float radiiPerSecond = 1.0f;
    const float step = radiiPerSecond * deltaSeconds / length;
    const auto direction = forward();
    // Z 轴向上，横移方向为视线与世界上方向的叉积归一化后的结果。
    position_[0] += (ahead * direction[0] + right * std::sin(yaw_)) * step;
    position_[1] += (ahead * direction[1] - right * std::cos(yaw_)) * step;
    position_[2] += ahead * direction[2] * step;
}

} // namespace dd_renderer
