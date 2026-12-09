#version 450
#extension GL_GOOGLE_include_directive : require
#include "model_vertex.glsl"

layout(push_constant, column_major) uniform ObjectTransform {
    mat4 M;
};

void main() {
    transformVertex(M);
}
