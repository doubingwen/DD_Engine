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
    vec4 emission;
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
    vec2 uv;
    vec3 normal;
    vec3 position;
    vec3 faceNormal;
};

// 主射线必须找最近交点，阴影射线只要遇到一个真正挡光的交点就可以结束。
bool traceSurface(vec3 origin, vec3 direction, bool shadow, out Hit hit) {
    rayQueryEXT ray;
    uint flags = shadow ? gl_RayFlagsTerminateOnFirstHitEXT : gl_RayFlagsNoneEXT;
    rayQueryInitializeEXT(ray, scene, flags, 0xff, origin, 0.0001, direction, 1.0e6);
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
    TriangleSample point = sampleTriangle(parts[hit.partIndex], rayQueryGetIntersectionPrimitiveIndexEXT(ray, true),
                                          rayQueryGetIntersectionBarycentricsEXT(ray, true));
    hit.uv = point.uv;
    hit.position = origin + direction * rayQueryGetIntersectionTEXT(ray, true);
    // 逆转置矩阵将模型空间法线变到世界空间，也支持非均匀缩放。
    mat3 normalMatrix = transpose(mat3(rayQueryGetIntersectionWorldToObjectEXT(ray, true)));
    hit.faceNormal = normalize(normalMatrix * point.faceNormal);
    hit.normal = dot(point.normal, point.normal) > 1e-10 ? normalize(normalMatrix * point.normal) : hit.faceNormal;
    if (dot(hit.faceNormal, hit.normal) < 0.0) hit.faceNormal = -hit.faceNormal;
    return true;
}

// 命中点能直接看见太阳时返回直射辐照度 / π。被遮挡只影响这一项，路径仍可继续。
vec3 sunlightAtHit(Hit hit, vec3 origin) {
    vec3 L = -lightDirection;
    float NoL = max(dot(hit.normal, L), 0.0);
    if (NoL <= 0.0 || dot(hit.faceNormal, L) <= 0.0 || lightIntensity == 0.0) return vec3(0.0);
    Hit blocker;
    if (traceSurface(origin, L, true, blocker)) return vec3(0.0);
    const float pi = 3.14159265;
    return lightColor * (lightIntensity * NoL / pi);
}

vec3 traceDiffusePath(vec3 origin, vec3 direction, uint seed) {
    vec3 radiance = vec3(0.0);
    vec3 throughput = vec3(1.0); // 从当前命中点传回圆盘时，沿途各表面保留的 RGB 比例。
    for (uint bounce = 0u; bounce < bounceCount; ++bounce) {
        Hit hit;
        // 未命中时没有天空补光，保留前面几跳已经收集到的光。
        if (!traceSurface(origin, direction, false, hit)) break;
        HitPart part = parts[hit.partIndex];
        if (dot(hit.faceNormal, direction) > 0.0) {
            if (part.doubleSided == 0u) break;
            hit.normal = -hit.normal;
            hit.faceNormal = -hit.faceNormal;
        }

        // 表面自己发出的光只经过之前的反射，不乘自身的反照率。
        uint first = part.firstTexture;
        vec3 emission = textureLod(materialMaps[nonuniformEXT(first + 2u)], hit.uv, 0.0).rgb * part.emission.rgb;
        radiance += throughput * emission;

        // 余弦加权采样使 Lambert 的 cosθ / π 与采样概率密度抵消，每跳只乘一次漫反射率。
        vec3 albedo = textureLod(materialMaps[nonuniformEXT(first)], hit.uv, 0.0).rgb * part.baseColor.rgb;
        float metallic = textureLod(materialMaps[nonuniformEXT(first + 1u)], hit.uv, 0.0).b * part.metallic;
        throughput *= clamp(albedo * (1.0 - metallic), 0.0, 1.0);
        if (all(equal(throughput, vec3(0.0)))) break;

        origin = hit.position + hit.faceNormal * 0.001;
        radiance += throughput * sunlightAtHit(hit, origin);
        if (bounce + 1u == bounceCount) break;

        // 每次反弹取新的方向。避免沿平滑法线采样时穿入三角形背面。
        uint bounceSeed = seed + 2u * bounce;
        vec3 local = sampleCosineHemisphere(random01(bounceSeed), random01(bounceSeed + 1u));
        direction = hemisphereBasis(hit.normal) * local;
        if (dot(hit.faceNormal, direction) <= 0.0) break;
    }
    return radiance;
}
