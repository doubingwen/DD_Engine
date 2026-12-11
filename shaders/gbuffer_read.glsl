// uv 取像素中心；inverseVP 使用无抖动的投影，Vulkan 深度位于 [0, 1]。
vec3 reconstructWorldPosition(vec2 uv, float depth) {
    vec4 world = inverseVP * vec4(uv * 2.0 - 1.0 - jitter.xy, depth, 1.0);
    return world.xyz / world.w;
}

// 还原 GeometryPass 存储的八面体编码单位法线。
vec3 decodeNormal(vec2 xy) {
    vec3 n = vec3(xy, 1.0 - abs(xy.x) - abs(xy.y));
    if (n.z < 0.0) {
        vec2 quadrant = mix(vec2(-1.0), vec2(1.0), greaterThanEqual(xy, vec2(0.0)));
        n.xy = (1.0 - abs(xy.yx)) * quadrant;
    }
    return normalize(n);
}
