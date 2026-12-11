// SurfelPlus 相机相对网格。region 0 为中心立方体，1～6 依次为 +X、-X、+Y、-Y、+Z、-Z。
const int surfelGridResolution = 64;
const int surfelGridLayers = 16;
const float surfelGridWidth = 96.0;
const float surfelGridGrowth = 1.3;
const uint invalidSurfelCell = 0xffffffffu;

// 给定面内投影坐标（面边界为 -1 和 +1），返回横纵格号。
ivec2 surfelFaceCell(vec2 projected) {
    ivec2 uv = ivec2(ceil(projected * (0.5 * surfelGridResolution))) + surfelGridResolution / 2 - 1;
    return clamp(uv, ivec2(0), ivec2(surfelGridResolution - 1));
}

// 中心区返回 (x, y, z, region)，外区返回 (layer, u, v, region)。region = -1 表示超出网格。
ivec4 surfelGridCell(vec3 worldPosition, vec3 cameraPosition) {
    vec3 p = worldPosition - cameraPosition;
    vec3 a = abs(p);
    float depth = max(a.x, max(a.y, a.z));
    const float halfWidth = 0.5 * surfelGridWidth;
    const float spacing = surfelGridWidth / float(surfelGridResolution);
    if (depth <= halfWidth) {
        precise vec3 fromMin = p + halfWidth;
        ivec3 xyz = ivec3(floor(fromMin / spacing));
        // 正边界也属于中心区，应落在最后一格。
        return ivec4(clamp(xyz, ivec3(0), ivec3(surfelGridResolution - 1)), 0);
    }

    // 立方体棱角处按 X、Y、Z 顺序选择主轴。负方向沿用 SurfelPlus 的面内坐标朝向。
    int axis;
    vec2 transverse;
    if (a.x == depth) {
        axis = 0;
        transverse = p.yz;
    } else if (a.y == depth) {
        axis = 1;
        transverse = p.xz;
    } else {
        axis = 2;
        transverse = p.xy;
    }
    int region = 2 * axis + (p[axis] > 0.0 ? 1 : 2);
    ivec2 uv = surfelFaceCell(transverse / p[axis]);

    // 外层厚度依次为 spacing、spacing * growth、spacing * growth²……
    float layerEnd = halfWidth;
    float thickness = spacing;
    for (int layer = 0; layer < surfelGridLayers; ++layer) {
        layerEnd += thickness;
        if (depth < layerEnd) return ivec4(layer, uv, region);
        thickness *= surfelGridGrowth;
    }
    return ivec4(-1);
}

uint surfelGridIndex(ivec4 cell) {
    const int n = surfelGridResolution;
    if (cell.w < 0) return invalidSurfelCell;
    if (cell.w == 0) return uint(cell.x + n * (cell.y + n * cell.z));
    int faceLayer = (cell.w - 1) * surfelGridLayers + cell.x;
    return uint(n * n * n + (faceLayer * n + cell.y) * n + cell.z);
}
