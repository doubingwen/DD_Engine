#include "dd/renderer/model_camera.h"

#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/geometric.hpp>
#include <glm/matrix.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace dd_renderer {
namespace {
constexpr float pitchLimit = 89.0f * std::numbers::pi_v<float> / 180.0f;
}

ModelCamera::ModelCamera() noexcept
    : yaw_(-0.75f * std::numbers::pi_v<float>), pitch_(std::atan2(-1.55f, std::hypot(2.0f, 2.0f))) {
    position_ = -3.0f * forward();
}

void ModelCamera::setPose(const glm::vec3& position, const glm::vec3& target) noexcept {
    position_ = position;
    const glm::vec3 direction = target - position;
    if (direction == glm::vec3{0.0f}) return;

    const float horizontal = std::hypot(direction.x, direction.y);
    if (horizontal > 0.0f) yaw_ = std::atan2(direction.y, direction.x);
    pitch_ = std::clamp(std::atan2(direction.z, horizontal), -pitchLimit, pitchLimit);
}

void ModelCamera::look(float deltaX, float deltaY) noexcept {
    constexpr float radiansPerPixel = 0.003f;
    yaw_ = std::remainder(yaw_ - deltaX * radiansPerPixel, 2.0f * std::numbers::pi_v<float>);
    pitch_ = std::clamp(pitch_ - deltaY * radiansPerPixel, -pitchLimit, pitchLimit);
}

glm::vec3 ModelCamera::forward() const noexcept {
    const float horizontal = std::cos(pitch_);
    return {horizontal * std::cos(yaw_), horizontal * std::sin(yaw_), std::sin(pitch_)};
}

glm::vec3 ModelCamera::rightDirection() const noexcept {
    return {std::sin(yaw_), -std::cos(yaw_), 0.0f};
}

Matrix4 ModelCamera::viewMatrix() const noexcept {
    // 先从原点计算朝向，再应用位置，保留远离原点时的视线精度。
    const Matrix4 rotation = glm::lookAtRH(glm::vec3{0.0f}, forward(), glm::vec3{0.0f, 0.0f, 1.0f});
    return glm::translate(rotation, -position_);
}

Matrix4 ModelCamera::projectionMatrix(float aspect) noexcept {
    constexpr float shortAxisFov = 42.0f * std::numbers::pi_v<float> / 180.0f;
    Matrix4 projection = glm::perspectiveRH_ZO(shortAxisFov, std::max(1.0f, aspect), nearPlane, farPlane);
    // 固定短边视场角。视口高度取正，由投影翻转 Y。
    projection[1][1] *= -std::min(1.0f, aspect);
    return projection;
}

CameraView ModelCamera::buildView(float aspect) const noexcept {
    const Matrix4 view = viewMatrix();
    const Matrix4 projection = projectionMatrix(aspect);
    const Matrix4 viewProjection = projection * view;
    return {position_, view, projection, viewProjection, glm::inverse(viewProjection)};
}

//返回包围这个级联的球体的中心和半径，方便计算正交投影矩阵
ModelCamera::FrustumSliceBounds ModelCamera::frustumSliceBounds(float nearDepth, float farDepth,
                                                               float aspect) const noexcept {
    const auto projection = projectionMatrix(aspect);
    const float cornerSlope = glm::length(glm::vec2{1.0f / projection[0][0], 1.0f / projection[1][1]});
    const float middle = (nearDepth + farDepth) * 0.5f;
    const glm::vec3 center = position_ + forward() * middle;
    const float radius = std::hypot(farDepth - middle, farDepth * cornerSlope);
    return {center, radius};
}

void ModelCamera::move(float right, float ahead, float deltaSeconds) noexcept {
    const float length = std::hypot(right, ahead);
    if (length == 0.0f) return;

    constexpr float unitsPerSecond = 1.0f;
    const float step = unitsPerSecond * deltaSeconds / length;
    position_ += (ahead * forward() + right * rightDirection()) * step;
}

} // namespace dd_renderer
