// 从圆盘出发逐次追踪漫反射。每次命中都读取该表面的材质和光照。
// float 数组按 std430 紧密排列，对应 ModelVertex 的 12 个 float。
struct Vertex {
    float position[3];
    float uv[2];
    float normal[3];
    float tangent[4];
};
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer Vertices { Vertex data[]; };
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer Indices { uint data[]; };

// 对应 surfel_ray_pass.cpp 的 HitPart。indices 已经指向该部件的 firstIndex。
struct HitPart {
    Vertices vertices;
    Indices indices;
    vec4 baseColor;
    vec3 emission;
    uint firstEmitter; // 命中三角形在灯面表里的索引为 firstEmitter + triangle。
    float metallic;
    float alphaCutoff;
    uint firstTexture;
    uint doubleSided;
};
layout(set = 0, binding = 5, std430) readonly buffer HitTable { HitPart parts[]; };
layout(set = 0, binding = 6) uniform sampler2D materialMaps[];

struct TriangleSample {
    vec2 uv;
    vec3 normal;
    vec3 faceNormal;
};

vec3 vertexPosition(Vertex v) { return vec3(v.position[0], v.position[1], v.position[2]); }
vec2 vertexUV(Vertex v) { return vec2(v.uv[0], v.uv[1]); }
vec3 vertexNormal(Vertex v) { return vec3(v.normal[0], v.normal[1], v.normal[2]); }

TriangleSample sampleTriangle(HitPart part, uint triangle, vec2 barycentrics) {
    uint first = 3u * triangle;
    Vertex a = part.vertices.data[part.indices.data[first]];
    Vertex b = part.vertices.data[part.indices.data[first + 1u]];
    Vertex c = part.vertices.data[part.indices.data[first + 2u]];
    // Vulkan 返回顶点 B、C 的重心坐标，三个权重之和为 1。
    vec3 w = vec3(1.0 - barycentrics.x - barycentrics.y, barycentrics);
    TriangleSample result;
    result.uv = vertexUV(a) * w.x + vertexUV(b) * w.y + vertexUV(c) * w.z;
    result.normal = vertexNormal(a) * w.x + vertexNormal(b) * w.y + vertexNormal(c) * w.z;
    result.faceNormal = cross(vertexPosition(b) - vertexPosition(a), vertexPosition(c) - vertexPosition(a));
    return result;
}

struct Hit {
    uint partIndex;
    uint triangle;
    vec2 uv;
    vec3 normal;
    vec3 position;
    vec3 faceNormal;
};

// 主射线必须找最近交点，阴影射线只要遇到一个真正挡光的交点就可以结束。
bool traceSurface(vec3 origin, vec3 direction, float tMax, bool shadow, out Hit hit) {
    rayQueryEXT ray;
    uint flags = shadow ? gl_RayFlagsTerminateOnFirstHitEXT : gl_RayFlagsNoneEXT;
    rayQueryInitializeEXT(ray, scene, flags, 0xff, origin, 0.0001, direction, tMax);
    while (rayQueryProceedEXT(ray)) {
        // BLAS 中只有 MASK 三角形会返回候选交点。透明的纹理像素让射线继续穿过。
        uint index = rayQueryGetIntersectionInstanceCustomIndexEXT(ray, false)
                   + rayQueryGetIntersectionGeometryIndexEXT(ray, false);
        HitPart part = parts[index];
        TriangleSample samplePoint = sampleTriangle(part, rayQueryGetIntersectionPrimitiveIndexEXT(ray, false),
                                                    rayQueryGetIntersectionBarycentricsEXT(ray, false));
        float alpha = textureLod(materialMaps[nonuniformEXT(part.firstTexture)], samplePoint.uv, 0.0).a;
        if (alpha * part.baseColor.a >= part.alphaCutoff) rayQueryConfirmIntersectionEXT(ray);
    }
    if (rayQueryGetIntersectionTypeEXT(ray, true) == gl_RayQueryCommittedIntersectionNoneEXT) return false;
    if (shadow) return true;

    // 模型的起始偏移 + BLAS 内部件号 = 命中表下标。
    hit.partIndex = rayQueryGetIntersectionInstanceCustomIndexEXT(ray, true)
                  + rayQueryGetIntersectionGeometryIndexEXT(ray, true);
    hit.triangle = rayQueryGetIntersectionPrimitiveIndexEXT(ray, true);
    TriangleSample point = sampleTriangle(parts[hit.partIndex], hit.triangle, rayQueryGetIntersectionBarycentricsEXT(ray, true));
    hit.uv = point.uv;
    hit.position = origin + direction * rayQueryGetIntersectionTEXT(ray, true);
    // 逆转置矩阵将模型空间法线变到世界空间，也支持非均匀缩放。
    mat3 normalMatrix = transpose(mat3(rayQueryGetIntersectionWorldToObjectEXT(ray, true)));
    hit.faceNormal = normalize(normalMatrix * point.faceNormal);
    hit.normal = dot(point.normal, point.normal) > 1e-10 ? normalize(normalMatrix * point.normal) : hit.faceNormal;
    if (dot(hit.faceNormal, hit.normal) < 0.0) hit.faceNormal = -hit.faceNormal;
    return true;
}

#include "surfel_emitter.glsl"

// 每个漫反射命中点只抽一盏解析光。前面是局部光，最后一个位置留给开启的太阳。
vec3 sampleAnalyticLight(Hit hit, vec3 origin, uint seed) {
    bool sunEnabled = lightIntensity > 0.0 && any(greaterThan(lightColor, vec3(0.0)));
    uint count = localLightCount + uint(sunEnabled);
    if (count == 0u) return vec3(0.0);
    uint index = selectLightIndex(random01(seed), count);
    vec3 L = -lightDirection;
    vec3 radiance = lightColor * lightIntensity;
    if (index < localLightCount && !evaluateLocalLight(index, hit.position, L, radiance)) return vec3(0.0);
    float NoL = max(dot(hit.normal, L), 0.0);
    if (NoL <= 0.0 || dot(hit.faceNormal, L) <= 0.0) return vec3(0.0);
    vec3 shadowDirection = L;
    float tMax = 1.0e6;
    // 灯心极近时没有可测试的线段，直接保留光照。
    bool testShadow = true;
    if (index < localLightCount) testShadow = localShadowSegment(index, origin, shadowDirection, tMax);
    Hit blocker;
    if (testShadow && traceSurface(origin, shadowDirection, tMax, true, blocker)) return vec3(0.0);
    // 每盏灯的选中概率是 1/count，只有抽到的直接光乘以 count。
    return radiance * (NoL * float(count) / pi);
}

// 一个线程可能追踪多条路径，按圆盘归约后交给 Integrate。
struct PathLight {
    vec3 total;
    RayStats stats;
};

// 开启缓存时，轮盘赌在追踪和查缓存之间选择。失败分支也会贡献光照。
bool surviveRoulette(inout vec3 throughput, uint seed) {
    float p = min(1.0, dot(throughput, vec3(0.2126, 0.7152, 0.0722)));
    if (random01(seed) < 1.0 - p) return false;
    // 只有关闭缓存时，失败才真正终止路径，需要给存活分支补偿。
    if (cacheEnabled == 0u) throughput /= p;
    return true;
}

// 返回这一个方向的入射光。首段方向的 PDF 补偿由调用方处理，不改变后续轮盘赌的存活概率。
vec3 traceDiffusePath(uint sourceID, vec3 origin, vec3 direction, float directionPdf, uint seed,
                      out float firstHitDistance, inout RayStats stats) {
    firstHitDistance = 1.0e6; // 未命中时，方向深度按该盘的统计范围上限记录。
    vec3 radiance = vec3(0.0);
    vec3 throughput = vec3(1.0); // 从当前命中点传回圆盘时，沿途各表面保留的 RGB 比例。
    // W298 的休眠盘用较少的主路径探索更深的反弹。普通盘仍遵守界面选择的上限。
    bool sleeping = (recycleInfo[sourceID].status & surfelSleeping) != 0u;
    uint regularSteps = sleeping ? 2u * rayStep : rayStep;
    uint pathLimit = sleeping ? 2u * maxStep : maxStep;
    for (uint stepIndex = 1u; stepIndex <= pathLimit; ++stepIndex) {
        Hit hit;
        ++stats.tracedSegments; // 包含未命中，不含阴影射线。
        // 只有射线真正离开场景才采环境图。首跳权重为 1，后续跳还要考虑经过的表面。
        if (!traceSurface(origin, direction, 1.0e6, false, hit)) {
            radiance += throughput * sampleEnvironment(direction, environmentIntensity);
            break;
        }
        // 只记录从圆盘出发的第一段，后续反弹和阴影射线不改变这个距离。
        if (stepIndex == 1u) firstHitDistance = distance(origin, hit.position);
        HitPart part = parts[hit.partIndex];
        if (dot(hit.faceNormal, direction) > 0.0) {
            if (part.doubleSided == 0u) break;
            hit.normal = -hit.normal;
            hit.faceNormal = -hit.faceNormal;
        }

        // 表面自己发出的光只经过之前的反射，不乘自身的反照率。
        uint first = part.firstTexture;
        vec3 contribution = throughput * hitEmission(part, hit, origin, direction, directionPdf);

        // 余弦加权采样使 Lambert 的 cosθ / π 与采样概率密度抵消，每跳只乘一次漫反射率。
        vec3 albedo = textureLod(materialMaps[nonuniformEXT(first)], hit.uv, 0.0).rgb * part.baseColor.rgb;
        float metallic = textureLod(materialMaps[nonuniformEXT(first + 1u)], hit.uv, 0.0).b * part.metallic;
        throughput *= clamp(albedo * (1.0 - metallic), 0.0, 1.0);
        bool reflective = any(greaterThan(throughput, vec3(0.0)));
        origin = hit.position + hit.faceNormal * 0.001;
        // 每跳使用不同随机数，选灯、采样反弹方向和轮盘赌分开。
        uint bounceSeed = seed + 2u * (stepIndex - 1u);
        if (reflective) contribution += throughput * sampleAnalyticLight(hit, origin, bounceSeed ^ 0x68bc21ebu);
        radiance += contribution;
        if (!reflective) break;

        // 默认普通盘第 1～2 跳、休眠盘第 1～5 跳做轮盘赌。
        bool checkCache = stepIndex >= regularSteps;
        if (stepIndex < regularSteps) {
            if (rouletteEnabled != 0u && !surviveRoulette(throughput, bounceSeed ^ 0xa511e9b3u)) {
                ++stats.rouletteFailures;
                if (cacheEnabled == 0u) break;
                checkCache = true;
            }
        }

        // 缓存已包含邻盘看到的灯面，命中后不能再为下一跳单独加一次灯光。
#ifdef DD_SURFEL_CACHE
        if (checkCache && cacheEnabled != 0u) {
            vec3 cached;
            if (lookupBounceHistory(sourceID, hit.position, hit.normal, cached)) {
                radiance += throughput * cached;
                ++stats.cacheHits;
                break;
            }
            // 轮盘赌失败且没有可用缓存，沿原权重继续追踪。
            if (stepIndex < regularSteps) ++stats.rouletteFallbacks;
        }
#endif
        if (stepIndex == pathLimit) break;
        // 只有真的要继续反弹时，才为这一段同时抽灯面和余弦半球方向。
        radiance += throughput * sampleEmitter(origin, hit.normal, hit.faceNormal, bounceSeed, 0.0);
        vec3 local = sampleCosineHemisphere(random01(bounceSeed), random01(bounceSeed + 1u));
        direction = hemisphereBasis(hit.normal) * local;
        directionPdf = local.z / pi;
        if (dot(hit.faceNormal, direction) <= 0.0) break;
    }
    return radiance;
}
