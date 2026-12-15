#version 450
#extension GL_EXT_samplerless_texture_functions : require
#extension GL_GOOGLE_include_directive : require

#include "camera.glsl"
#include "gbuffer_read.glsl"

layout(set = 0, binding = 2) uniform texture2D cameraDepth;
layout(location = 0) in vec2 localPosition;
layout(location = 1) in vec3 worldPosition;
layout(location = 2) flat in float radius;
layout(location = 3) flat in vec3 color;
layout(location = 4) flat in vec2 centerPixel;
layout(location = 0) out vec4 outColor;

void main() {
    // 在切平面的局部坐标下裁出单位圆，斜看时自然投影成椭圆。
    float r = length(localPosition);
    float pixel = fwidth(r);
    if (r > 1.0) discard;

    // 只显示贴近当前可见表面的圆盘。留出少量厚度，避免共面深度误差造成破洞。
    float depth = texelFetch(cameraDepth, ivec2(gl_FragCoord.xy), 0).r;
    if (depth >= 1.0) discard;
    vec3 surface = reconstructWorldPosition(gl_FragCoord.xy / viewportSize, depth);
    if (distance(surface, worldPosition) > 0.1 * radius) discard;

    // 窄边线标出真实半径，亮点标出圆心。
    float width = clamp(pixel, 0.001, 0.1);
    float rim = smoothstep(1.0 - 1.5 * width, 1.0, r);
    float center = 1.0 - smoothstep(1.0, 2.0, distance(gl_FragCoord.xy, centerPixel));
    outColor = vec4(mix(color * (1.0 - 0.8 * rim), vec3(1.0), center), 1.0);
}
