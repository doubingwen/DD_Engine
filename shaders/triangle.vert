#version 450

layout(location = 0) in vec2 inPosition;
layout(location = 1) in vec3 inColor;

layout(push_constant) uniform RectangleTransform {
    float angleRadians;
    float aspectRatio;
} transform;

// 对应 triangle.frag 中 location = 0 的输入。
layout(location = 0) out vec3 vertexColor;

void main() {
    float c = cos(transform.angleRadians);
    float s = sin(transform.angleRadians);
    vec2 rotated = vec2(c * inPosition.x - s * inPosition.y,
                        s * inPosition.x + c * inPosition.y);
    // 以视口短边为基准，让局部坐标的两个轴在屏幕上具有相同的像素尺度。
    vec2 scale = vec2(min(1.0, 1.0 / transform.aspectRatio), min(1.0, transform.aspectRatio));
    gl_Position = vec4(rotated * scale, 0.0, 1.0);
    vertexColor = inColor;
}
