// 计数与填表共用这段枚举，确保两次访问完全相同的候选格子。
void visitCell(uint cellIndex, uint surfelID);

void visitInnerCells(vec3 p, float radius, uint id) {
    const float halfWidth = 0.5 * surfelGridWidth;
    const float spacing = surfelGridWidth / float(surfelGridResolution);
    if (any(greaterThan(abs(p), vec3(halfWidth + radius)))) return;

    ivec3 first = surfelGridCell(clamp(p - radius, -halfWidth, halfWidth), vec3(0)).xyz;
    ivec3 last  = surfelGridCell(clamp(p + radius, -halfWidth, halfWidth), vec3(0)).xyz;
    for (int z = first.z; z <= last.z; ++z)
    for (int y = first.y; y <= last.y; ++y)
    for (int x = first.x; x <= last.x; ++x) {
        ivec3 cell = ivec3(x, y, z);
        vec3 lo = vec3(cell) * spacing - halfWidth;
        vec3 delta = p - clamp(p, lo, lo + spacing);
        if (dot(delta, delta) <= radius * radius)
            visitCell(surfelGridIndex(ivec4(cell, 0)), id);
    }
}

// 外区由六个面展开。按层截取包围球，再把它的包围盒投影到面上；
// 跨面和跨层时都会登记。面内格子为保守候选，查询时再按实际圆盘筛选。
void visitOuterFace(vec3 p, float radius, uint id, int axis, int sign) {
    const float halfWidth = 0.5 * surfelGridWidth;
    float depth = p[axis] * sign;
    vec2 transverse = axis == 0 ? p.yz : (axis == 1 ? p.xz : p.xy);
    if (depth + radius < halfWidth || any(greaterThan(abs(transverse) - radius, vec2(depth + radius)))) return;
    transverse *= sign; // 负向外区的 UV 朝向与 surfelGridCell 相同。
    int region = 2 * axis + (sign > 0 ? 1 : 2);
    float nearDepth = halfWidth;
    float thickness = surfelGridWidth / float(surfelGridResolution);
    for (int layer = 0; layer < surfelGridLayers && nearDepth <= depth + radius; ++layer) {
        float farDepth = nearDepth + thickness;
        float lo = max(nearDepth, depth - radius);
        float hi = min(farDepth, depth + radius);
        if (lo <= hi) {
            vec2 a = transverse - radius, b = transverse + radius;
            vec2 uvMin = min(a / lo, a / hi), uvMax = max(b / lo, b / hi);
            if (all(lessThanEqual(uvMin, vec2(1))) && all(greaterThanEqual(uvMax, vec2(-1)))) {
                ivec2 first = surfelFaceCell(uvMin), last = surfelFaceCell(uvMax);
                for (int u = first.x; u <= last.x; ++u)
                for (int v = first.y; v <= last.y; ++v)
                    visitCell(surfelGridIndex(ivec4(layer, u, v, region)), id);
            }
        }
        nearDepth = farDepth;
        thickness *= surfelGridGrowth;
    }
}

void visitActiveSurfel() {
    uint activeIndex = gl_GlobalInvocationID.x;
    if (activeIndex >= aliveCount) return;
    uint id = alive[activeIndex];
    Surfel surfel = surfels[id];
    if (surfel.radius <= 0.0) return;
    vec3 p = surfel.position - eye.xyz;
    visitInnerCells(p, surfel.radius, id);
    for (int axis = 0; axis < 3; ++axis) {
        visitOuterFace(p, surfel.radius, id, axis, 1);
        visitOuterFace(p, surfel.radius, id, axis, -1);
    }
}
