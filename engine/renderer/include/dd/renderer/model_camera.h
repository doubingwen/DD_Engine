#pragma once

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

namespace dd_renderer {

// 列主序 4×4 矩阵，每四个 float 对应 GLSL mat4 的一列。
using Matrix4 = glm::mat4;
static_assert(sizeof(Matrix4) == 16 * sizeof(float));

/// 一次渲染使用的相机位置和无抖动矩阵，供物体变换计算和相机 UBO 上传共用。
struct CameraView {
    glm::vec3 position;
    Matrix4 view;
    Matrix4 projection;
    Matrix4 viewProjection;
    Matrix4 inverseViewProjection;
};

/// 透视相机绕自身位置转向，沿当前视线和横向移动，位置使用世界坐标。
class ModelCamera {
public:
    struct FrustumSliceBounds {
        glm::vec3 center;
        float radius;
    };

    static constexpr float nearPlane = 0.05f;
    static constexpr float farPlane = 100.0f;

    ModelCamera() noexcept;

    void setPose(const glm::vec3& position, const glm::vec3& target) noexcept;
    void look(float deltaX, float deltaY) noexcept;
    void move(float right, float ahead, float deltaSeconds) noexcept;
    [[nodiscard]] const glm::vec3& position() const noexcept { return position_; }
    [[nodiscard]] glm::vec3 forward() const noexcept;
    [[nodiscard]] Matrix4 viewMatrix() const noexcept;
    [[nodiscard]] static Matrix4 projectionMatrix(float aspect) noexcept;
    [[nodiscard]] CameraView buildView(float aspect) const noexcept;
    // 深度沿相机前向为正，返回该视锥区间在世界空间中的包围球。
    [[nodiscard]] FrustumSliceBounds frustumSliceBounds(float nearDepth, float farDepth, float aspect) const noexcept;

private:
    [[nodiscard]] glm::vec3 rightDirection() const noexcept;
    glm::vec3 position_;
    float yaw_;
    float pitch_;
};

} // namespace dd_renderer
