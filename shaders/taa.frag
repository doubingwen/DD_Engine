#version 450
#extension GL_EXT_samplerless_texture_functions : require

layout(set = 0, binding = 0) uniform texture2D currentColor;
layout(set = 0, binding = 1) uniform texture2D motionMap;
layout(set = 0, binding = 2) uniform texture2D previousHistory;
layout(location = 0) out vec4 displayColor;
layout(location = 1) out vec4 nextHistory;

void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    ivec2 size = textureSize(currentColor, 0);
    vec3 current = texelFetch(currentColor, pixel, 0).rgb;
    vec4 motion = texelFetch(motionMap, pixel, 0);
    vec2 previousUV = gl_FragCoord.xy / vec2(size) - motion.xy;
    vec3 resolved = current;
    if (motion.z > 0.0 && all(greaterThanEqual(previousUV, vec2(0))) && all(lessThan(previousUV, vec2(1)))) {
        // 双线性采样的四个邻居逐个验深，避免前景颜色越过遮挡边缘。
        vec2 position = previousUV * vec2(size) - 0.5;
        ivec2 base = ivec2(floor(position));
        vec2 fraction = fract(position);
        float validWeight = 0.0;
        vec3 history = vec3(0);
        for (int y = 0; y < 2; ++y) {
            for (int x = 0; x < 2; ++x) {
                ivec2 coord = clamp(base + ivec2(x, y), ivec2(0), size - 1);
                vec4 sampleValue = texelFetch(previousHistory, coord, 0);
                if (sampleValue.a <= 0.0 || abs(sampleValue.a - motion.z) > max(0.015, 0.015 * motion.z)) continue;
                vec2 w = mix(1.0 - fraction, fraction, bvec2(x == 1, y == 1));
                float weight = w.x * w.y;
                history += weight * sampleValue.rgb;
                validWeight += weight;
            }
        }
        if (validWeight > 0.001) {
            vec3 low = current, high = current;
            for (int y = -1; y <= 1; ++y) {
                for (int x = -1; x <= 1; ++x) {
                    vec3 color = texelFetch(currentColor, clamp(pixel + ivec2(x,y), ivec2(0), size - 1), 0).rgb;
                    low = min(low, color);
                    high = max(high, color);
                }
            }
            history = clamp(history / validWeight, low, high);
            resolved = mix(current, history, 0.875 * validWeight);
        }
    }
    displayColor = vec4(resolved, 1);
    nextHistory = vec4(resolved, motion.w);
}
