// 延迟光照和 Surfel 追踪共用一张线性 HDR 全景图，各自指定 set 编号。
layout(set = ENVIRONMENT_SET, binding = 0) uniform sampler2D environmentMap;

vec3 sampleEnvironment(vec3 direction, float intensity) {
    if (intensity <= 0.0) return vec3(0.0);
    // 世界空间 +Z 向上。方位角绕 Z 轴，天顶映射到第一行。正对极点时避免 atan(0, 0)。
    vec3 d = normalize(direction);
    const float invPi = 0.31830988618;
    float longitude = dot(d.xy, d.xy) > 1e-12 ? atan(d.y, d.x) : 0.0;
    vec2 uv = vec2(0.5 + longitude * (0.5 * invPi), acos(clamp(d.z, -1.0, 1.0)) * invPi);
    return textureLod(environmentMap, uv, 0.0).rgb * intensity;
}
