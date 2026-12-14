// 计数与填表共用这段枚举，确保两次访问完全相同的候选格子。
void visitCell(uint cellIndex, uint surfelID);

//中心区域，拿到这个圆盘AABB 拿到min和max 找到有可能包含的格子，将遍历很多格子减少到只遍历 min到max范围的格子
void visitInnerCells(vec3 p, float radius, uint id) {
    const float halfWidth = 0.5 * surfelGridWidth;
    const float spacing = surfelGridWidth / float(surfelGridResolution);
    // 圆心可能在中心区外。只有包围球在某个轴上完全越过边界时，才直接排除。
    if (any(greaterThan(abs(p), vec3(halfWidth + radius)))) return;

    // 把包围球的外接盒裁到中心区，再将两个对角点换算为候选格号的上下限。
    // p 已经减过相机位置，因此传入 vec3(0)，避免再减一次。
    ivec3 first = surfelGridCell(clamp(p - radius, -halfWidth, halfWidth), vec3(0)).xyz;
    ivec3 last  = surfelGridCell(clamp(p + radius, -halfWidth, halfWidth), vec3(0)).xyz;
    //这就是遍历这个min和max范围的格子
    for (int z = first.z; z <= last.z; ++z)
    for (int y = first.y; y <= last.y; ++y)
    for (int x = first.x; x <= last.x; ++x) {
    //经典的图形学算法 Sphere-AABB Intersection（球体与轴对齐包围盒相交检测）。
        ivec3 cell = ivec3(x, y, z);
        // 由格号反推该格的空间范围 [lo, lo + spacing]，与 p 使用同一相机相对坐标系。
        vec3 lo = vec3(cell) * spacing - halfWidth;
        // clamp 找到格子内离圆心最近的点。距离平方不超过半径平方时，登记这个圆盘。
        vec3 delta = p - clamp(p, lo, lo + spacing);
        if (dot(delta, delta) <= radius * radius)
        // 这个格子与圆盘相交，登记它。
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
        // 取当前层与包围球沿主轴的重叠区间。lo > hi 表示这一层不可能被覆盖。
        float lo = max(nearDepth, depth - radius);
        float hi = min(farDepth, depth + radius);
        if (lo <= hi) {
            // 分别投影到重叠区间的近端和远端，取能覆盖两端的 UV 范围，再遍历其中的格子。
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
    //当前处理线程是否超过 surfel数量
    if (activeIndex >= aliveCount || activeIndex >= alive.length()) return;
    uint id = alive[activeIndex];
    if (id >= surfels.length()) return;
    //获取当前surfel 的数据
    Surfel surfel = surfels[id];
    if (!(surfel.radius > 0.0) || isinf(surfel.radius)) return;
    // 圆盘中心和相机位置都存世界坐标。相机移动后重新计算 p，保留圆盘原有的世界位置。
    vec3 p = surfel.position - eye.xyz;
    // 同一个圆盘可能跨过中心区边界或多个外区的交界，因此中心区和六个面都要检查。
    visitInnerCells(p, surfel.radius, id);
    for (int axis = 0; axis < 3; ++axis) {
        visitOuterFace(p, surfel.radius, id, axis, 1);
        visitOuterFace(p, surfel.radius, id, axis, -1);
    }
}
