#version 450

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec2 inUV;
layout(location = 0) out vec2 uv;
layout(push_constant, column_major) uniform ShadowTransform {
    mat4 lightViewProjection;
    mat4 M;
};

void main() {
    uv = inUV;
    gl_Position = lightViewProjection * M * vec4(inPosition, 1.0);
}
