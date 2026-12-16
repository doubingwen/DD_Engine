#version 450
#extension GL_EXT_samplerless_texture_functions : require
#extension GL_GOOGLE_include_directive : require

#include "camera.glsl"
#include "gbuffer_read.glsl"

layout(set = 0, binding = 2) uniform texture2D cameraDepth;
layout(set = 0, binding = 3) uniform texture2D worldNormals;
layout(set = 0, binding = 4) uniform texture2D gatheredMap;
layout(push_constant) uniform Display { uint showBounce; };
layout(location = 0) out vec4 outColor;

#include "surfel_upsample.glsl"

void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    float depth = texelFetch(cameraDepth, pixel, 0).r;
    if (depth >= 1.0) {
        outColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }
    vec3 position = reconstructWorldPosition(gl_FragCoord.xy / viewportSize, depth);
    vec3 normal = decodeNormal(texelFetch(worldNormals, pixel, 0).ba);
    vec3 lighting = upsampleLighting(pixel, position, normal);
    // 深蓝表示没有可用样本。B 只在显示时提亮并压缩 HDR，不修改池中的线性 RGB。
    vec3 color;
    if (lighting.r < 0.0) color = vec3(0.01, 0.035, 0.10);
    else if (showBounce != 0u) color = 1.0 - exp(-4.0 * lighting);
    else color = vec3(mix(0.02, 1.0, lighting.r));
    outColor = vec4(color, 1.0);
}
