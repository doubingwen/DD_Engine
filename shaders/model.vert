#version 450

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec2 inUV;
layout(location = 0) out vec2 uv;

layout(push_constant) uniform View {
    vec3 center;
    float radius;
    float aspect;
} view;

void main() {
    // 固定正交相机，从房间敞开的方向看向包围盒中心。模型的 Z 轴向上。
    vec3 toEye = normalize(vec3(2.0, 2.0, 1.55));
    vec3 right = normalize(cross(vec3(0, 0, 1), toEye));
    vec3 up = cross(toEye, right);
    vec3 p = (inPosition - view.center) / view.radius;
    vec2 xy = vec2(dot(p, right), -dot(p, up));
    vec2 scale = vec2(min(1.0, 1.0 / view.aspect), min(1.0, view.aspect));
    gl_Position = vec4(xy * scale * 0.95, 0.5 - 0.48 * dot(p, toEye), 1.0);
    uv = inUV;
}
