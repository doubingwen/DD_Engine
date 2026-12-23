// 反弹计算用 set 2，延迟光照和透明物体用 set 3。布局与 LightGpuResources 一致。
struct LocalLight {
    vec4 positionRange;  // xyz 世界位置，w 为最大照射距离，0 表示不截断
    vec4 colorIntensity; // 线性 RGB 与发光强度
    vec4 directionOuter; // xyz 为从灯指向场景的方向，w 为外锥余弦，点光用 -1
    vec4 innerCone;      // x 为内锥余弦，剩余分量留空以保持 std140 对齐
};
layout(set = LIGHTING_SET, binding = 1, std140) uniform LocalLights {
    uint localLightCount;
    LocalLight localLights[128];
};

// 只在 count > 0 时调用。每盏灯对应 [0, 1) 内一段等宽区间。
uint selectLightIndex(float u, uint count) {
    return min(uint(u * float(count)), count - 1u);
}

// 返回到灯的方向和到达表面的光强。法线余弦、遮挡、BRDF 由调用方处理。
bool evaluateLocalLight(uint index, vec3 position, out vec3 L, out vec3 radiance) {
    LocalLight lamp = localLights[index];
    vec3 toLight = lamp.positionRange.xyz - position;
    float d2 = dot(toLight, toLight);
    if (d2 <= 1e-12) return false;
    L = toLight * inversesqrt(d2);
    // 灯心附近限制衰减分母，避免与理想点光源距离极小时亮度发散。
    float attenuation = 1.0 / max(d2, 0.01);
    float range = lamp.positionRange.w;
    if (range > 0.0) {
        float ratio2 = d2 / (range * range);
        attenuation *= max(1.0 - ratio2 * ratio2, 0.0);
    }
    float outer = lamp.directionOuter.w;
    if (outer > -1.0) {
        float cosine = dot(-L, lamp.directionOuter.xyz);
        float cone = clamp((cosine - outer) / max(lamp.innerCone.x - outer, 1e-7), 0.0, 1.0);
        attenuation *= cone * cone;
    }
    radiance = lamp.colorIntensity.rgb * (lamp.colorIntensity.w * attenuation);
    return any(greaterThan(radiance, vec3(0.0)));
}

// 从偏移后的起点重新瞄准灯心。阴影射线只检查起点和光源之间的遮挡物。
bool localShadowSegment(uint index, vec3 origin, out vec3 direction, out float tMax) {
    vec3 toLight = localLights[index].positionRange.xyz - origin;
    float d = length(toLight);
    tMax = d - 0.0001;
    if (tMax <= 0.0001) return false;
    direction = toLight / d;
    return true;
}
