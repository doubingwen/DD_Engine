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

std::array<float, 3> ModelCamera::rightDirection() const noexcept {
    return {std::sin(yaw_), -std::cos(yaw_), 0.0f};
}

Matrix4 ModelCamera::viewMatrix() const noexcept {
    const auto right = rightDirection();
    const auto front = forward();
    // 相机上方向 = right × front；右手观察空间中，相机朝向 -Z。
    const std::array<float, 3> up{
        right[1] * front[2], -right[0] * front[2],
        right[0] * front[1] - right[1] * front[0],
    };
    const auto dotEye = [this](const std::array<float, 3>& axis) {
        return axis[0] * position_[0] + axis[1] * position_[1] + axis[2] * position_[2];
    };
    // 前三列表示坐标轴变换，最后一列让相机自身的位置变换到原点。
    return {
        right[0], up[0], -front[0], 0.0f,
        right[1], up[1], -front[1], 0.0f,
        right[2], up[2], -front[2], 0.0f,
        -dotEye(right), -dotEye(up), dotEye(front), 1.0f,
    };
}

Matrix4 ModelCamera::projectionMatrix(float aspect) noexcept {
    constexpr float shortAxisFov = 42.0f * std::numbers::pi_v<float> / 180.0f;
    constexpr float nearPlane = 0.05f;
    constexpr float farPlane = 100.0f;
    const float focal = 1.0f / std::tan(shortAxisFov * 0.5f);
    const float scaleX = focal * std::min(1.0f, 1.0f / aspect);
    const float scaleY = focal * std::min(1.0f, aspect);
    constexpr float zScale = farPlane / (nearPlane - farPlane);
    // 前方为 -Z。clip.w = -z，透视除法后近、远平面的深度分别为 0、1。
    // 视口高度取正，P 的第二列负责翻转 Y。
    return {
        scaleX, 0.0f, 0.0f, 0.0f,
        0.0f, -scaleY, 0.0f, 0.0f,
        0.0f, 0.0f, zScale, -1.0f,
        0.0f, 0.0f, nearPlane * zScale, 0.0f,
    };
}

void ModelCamera::move(float right, float ahead, float deltaSeconds) noexcept {
    const float length = std::hypot(right, ahead);
    if (length == 0.0f) return;

    constexpr float radiiPerSecond = 1.0f;
    const float step = radiiPerSecond * deltaSeconds / length;
    const auto direction = forward();
    const auto lateral = rightDirection();
    for (std::size_t i = 0; i < position_.size(); ++i) {
        position_[i] += (ahead * direction[i] + right * lateral[i]) * step;
    }
}

} // namespace dd_renderer
