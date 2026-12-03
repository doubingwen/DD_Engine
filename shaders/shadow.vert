#version 450

layout(location = 0) in vec3 inPosition;
layout(push_constant, column_major) uniform ShadowTransform {
    mat4 lightViewProjection;
    mat4 M;
};

void main() {
    gl_Position = lightViewProjection * M * vec4(inPosition, 1.0);
}
