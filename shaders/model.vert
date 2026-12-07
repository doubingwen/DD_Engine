#version 450

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec2 inUV;
layout(location = 2) in vec3 inNormal;
layout(location = 3) in vec4 inTangent;
layout(location = 0) out vec2 uv;
layout(location = 1) out vec3 worldPosition;
layout(location = 2) out vec3 worldNormal;
layout(location = 3) out vec4 worldTangent;
layout(location = 4) out vec3 toCamera;
layout(location = 5) out float viewDepth;

layout(push_constant, column_major) uniform ObjectTransform {
    mat4 M;
};

layout(set = 1, binding = 0, std140, column_major) uniform Camera {
    mat4 V;
    mat4 P;
    vec4 eye;
};

void main() {
    vec4 world = M * vec4(inPosition, 1.0);
    vec4 viewPosition = V * world;
    mat3 linear = mat3(M);
    gl_Position = P * viewPosition;
    worldPosition = world.xyz;
    float orientation = sign(determinant(linear));
    vec3 normal = orientation == 0.0 ? vec3(0.0) : transpose(inverse(linear)) * inNormal;
    worldNormal = dot(normal, normal) > 0.0 ? normalize(normal) : vec3(0.0);
    vec3 tangent = linear * inTangent.xyz;
    worldTangent = vec4(dot(tangent, tangent) > 0.0 ? normalize(tangent) : vec3(0.0), inTangent.w * orientation);
    toCamera = eye.xyz - world.xyz;
    viewDepth = -viewPosition.z;
    uv = inUV;
}
