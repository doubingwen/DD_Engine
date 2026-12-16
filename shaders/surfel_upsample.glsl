// 正常光照和调试视图共用。返回线性值，-1 表示附近没有可用圆盘。
// Generate 已完成圆盘之间的插值。这里只把半分辨率结果放大到窗口大小。
// 半分辨率采样点 (x, y) 对应原图像素 (2x, 2y)，而非 2×2 块的中心。
vec3 upsampleLighting(ivec2 pixel, vec3 position, vec3 normal) {
    ivec2 base = pixel / 2;
    float pixelSize = 2.0 * distance(eye.xyz, position) / (abs(P[1][1]) * viewportSize.y);
    vec3 sum = vec3(0.0);
    float total = 0.0;
    for (int y = 0; y <= 1; ++y)
    for (int x = 0; x <= 1; ++x) {
        ivec2 samplePixel = base + ivec2(x, y);
        ivec2 source = 2 * samplePixel;
        if (any(greaterThanEqual(source, textureSize(cameraDepth, 0)))) continue;
        // 偶数坐标正好落在采样点上，奇数坐标与两侧采样点等距。
        if (any(greaterThan(abs(source - pixel), ivec2(1)))) continue;
        vec3 value = texelFetch(gatheredMap, samplePixel, 0).rgb;
        if (value.r < 0.0) continue;

        // 用法线和相对切平面的高度抑制前景轮廓处的跨表面混合。
        vec3 sampleNormal = decodeNormal(texelFetch(worldNormals, source, 0).ba);
        float depth = texelFetch(cameraDepth, source, 0).r;
        vec3 samplePosition = reconstructWorldPosition((vec2(source) + 0.5) / viewportSize, depth);
        float height = abs(dot(samplePosition - position, normal));
        float weight = smoothstep(0.65, 0.95, dot(normal, sampleNormal))
                     * (1.0 - smoothstep(pixelSize, 3.0 * pixelSize, height));
        sum += weight * value;
        total += weight;
    }
    return total > 0.0 ? sum / total : vec3(-1.0);
}
