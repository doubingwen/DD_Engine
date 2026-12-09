#version 450
#extension GL_GOOGLE_include_directive : require

#include "model_vertex.glsl"

layout(location = 6) out vec4 currentClip;
layout(location = 7) out vec4 previousClip;

layout(push_constant, column_major) uniform ObjectTransform {
    mat4 M;
    mat4 previousMVP;
};

void main() {
    currentClip = transformVertex(M);
    previousClip = previousMVP * vec4(inPosition, 1.0);
}
