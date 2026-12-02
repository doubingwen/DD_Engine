#version 450

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec2 inUV;
layout(location = 0) out vec2 uv;

layout(push_constant) uniform View {
    vec3 center;
    float radius;
    vec3 cameraPosition;
    float aspect;
    vec3 cameraForward;
} view;

void main() {
    // 模型的 Z 轴向上。将相对相机的位置投影到当前相机的三个轴。
    vec3 right = normalize(cross(view.cameraForward, vec3(0, 0, 1)));
    vec3 up = cross(right, view.cameraForward);
    vec3 p = (inPosition - view.center) / view.radius - view.cameraPosition;
    vec2 xy = vec2(dot(p, right), -dot(p, up));
    float depth = dot(p, view.cameraForward);
    vec2 scale = vec2(min(1.0, 1.0 / view.aspect), min(1.0, view.aspect));
    // 短边视场角为 42 度。透视除法后，近、远平面分别映射到 Vulkan 的深度 0 和 1。
    const float focalLength = 1.0 / tan(radians(42.0) * 0.5);
    const float nearPlane = 0.05;
    const float farPlane = 100.0;
    float clipZ = farPlane * (depth - nearPlane) / (farPlane - nearPlane);
    gl_Position = vec4(xy * scale * focalLength, clipZ, depth);
    uv = inUV;
}
