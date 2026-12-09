#version 450
#extension GL_GOOGLE_include_directive : require

#include "material_alpha.glsl"

layout(location = 0) in vec2 uv;
layout(set = 0, binding = 0) uniform sampler2D baseColor;

void main() {
    if (material.alphaCutoff > 0.0 && texture(baseColor, uv).a * material.baseColorFactor.a < material.alphaCutoff) discard;
}
