// 同一个发光三角形既可能被主动选中，也可能被半球射线命中。用 MIS 分摊两者的贡献。
const float pi = 3.14159265;

// 对应 SurfelAccelerationStructure::EmissiveTriangle。每个实例使用自己的世界空间顶点。
struct EmissiveTriangle {
    vec3 a;
    float areaPdf; // 选中该三角形的概率 / 世界空间面积
    vec3 b;
    uint partIndex;
    vec3 c;
    uint triangle;
    float aliasProbability;
    uint aliasIndex;
};
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer EmitterTable {
    EmissiveTriangle data[];
};

// 将灯面上的面积 PDF 转成方向 PDF，才能与半球采样的 PDF 比较。
float emitterPdf(float areaPdf, float distanceSquared, float lightCosine) {
    return areaPdf * distanceSquared / max(lightCosine, 1e-8);
}

// 幂启发式 p² / (p² + q²)。两种策略各抽一次，交换 p、q 后权重相加为 1。
float misWeight(float p, float q) {
    float ratio = q / max(p, 1e-20);
    return 1.0 / (1.0 + ratio * ratio);
}

vec3 emissionAt(HitPart part, vec2 uv) {
    return part.emission * textureLod(materialMaps[nonuniformEXT(part.firstTexture + 2u)], uv, 0.0).rgb;
}

// 半球射线直接撞到灯具时，只对自发光加权，灯面反射的光另算。
vec3 hitEmission(HitPart part, Hit hit, vec3 origin, vec3 direction, float directionPdf) {
    if (!any(greaterThan(part.emission, vec3(0.0)))) return vec3(0.0);
    vec3 emission = emissionAt(part, hit.uv);
    if (emitterCount == 0u || part.firstEmitter == 0xffffffffu) return emission;
    float areaPdf = emitters.data[part.firstEmitter + hit.triangle].areaPdf;
    vec3 delta = hit.position - origin;
    float lightPdf = emitterPdf(areaPdf, dot(delta, delta), abs(dot(hit.faceNormal, direction)));
    return emission * misWeight(directionPdf, lightPdf);
}

// 主动从发光三角形上抽一个点。只在确实有贡献时发射一条到灯面的阴影射线。
vec3 sampleEmitter(vec3 origin, vec3 normal, vec3 faceNormal, uint seed, float guideScale) {
    if (emitterCount == 0u) return vec3(0.0);
    uint rng = hash32(seed ^ 0x94d049bbu);
    // 别名表先均匀抽一格，再决定保留自己还是使用备选三角形。
    uint index = selectLightIndex(random01(rng), emitterCount);
    if (random01(rng + 1u) >= emitters.data[index].aliasProbability)
        index = emitters.data[index].aliasIndex;
    EmissiveTriangle lamp = emitters.data[index];
    if (lamp.areaPdf <= 0.0) return vec3(0.0);

    // 平方根变换让采样点按三角形面积均匀分布。位置和 UV 使用同一组重心坐标。
    float r = sqrt(random01(rng + 2u));
    float v = random01(rng + 3u);
    vec2 bary = r * vec2(1.0 - v, v);
    vec3 point = (1.0 - r) * lamp.a + bary.x * lamp.b + bary.y * lamp.c;
    vec3 delta = point - origin;
    float d2 = dot(delta, delta);
    if (d2 <= 4e-8) return vec3(0.0);
    float d = sqrt(d2);
    vec3 L = delta / d;
    float cosine = dot(normal, L);
    if (cosine <= 0.0 || dot(faceNormal, L) <= 0.0) return vec3(0.0);

    HitPart part = parts[lamp.partIndex & 0x7fffffffu];
    vec3 lightNormal = normalize(cross(lamp.b - lamp.a, lamp.c - lamp.a));
    if ((lamp.partIndex & 0x80000000u) != 0u) lightNormal = -lightNormal;
    float lightCosine = dot(lightNormal, -L);
    if (part.doubleSided != 0u) lightCosine = abs(lightCosine);
    if (lightCosine <= 0.0) return vec3(0.0);
    vec2 uv = sampleTriangle(part, lamp.triangle, bary).uv;
    if (part.alphaCutoff > 0.0) {
        float alpha = textureLod(materialMaps[nonuniformEXT(part.firstTexture)], uv, 0.0).a;
        if (alpha * part.baseColor.a < part.alphaCutoff) return vec3(0.0);
    }
    vec3 emission = emissionAt(part, uv);
    if (!any(greaterThan(emission, vec3(0.0)))) return vec3(0.0);
    Hit blocker;
    if (traceSurface(origin, L, d - 0.0001, true, blocker)) return vec3(0.0);

    float lightPdf = emitterPdf(lamp.areaPdf, d2, lightCosine);
    float directionPdf = cosine / pi;
#ifdef DD_SURFEL_GUIDING
    if (guideScale > 0.0)
        directionPdf *= guideDensity(transpose(hemisphereBasis(normal)) * L, guideScale);
#endif
    return emission * (cosine / pi) * (misWeight(lightPdf, directionPdf) / lightPdf);
}
