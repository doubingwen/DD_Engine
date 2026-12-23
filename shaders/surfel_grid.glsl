// 隐式网格只保存每格的引用信息。格子的空间边界由相机位置和下列参数按需算出。
// region 0 为中心立方体，1～6 依次为 +X、-X、+Y、-Y、+Z、-Z 六个外区。
#include "surfel_grid_config.h"
const float surfelGridWidth = 96.0; // 中心区边长，三个轴相对相机的范围均为 [-48, 48]。
const float surfelGridGrowth = 1.3; // 外区沿主轴的层厚每向外一层乘以 1.3。
const uint invalidSurfelCell = 0xffffffffu;

// 到相机的最大轴向偏移决定所在网格区域。相机原地转向时这个距离不变。
float surfelGridDepth(vec3 cameraOffset) {
    vec3 a = abs(cameraOffset);
    return max(a.x, max(a.y, a.z));
}

// Generate 和 Update 共用。新圆盘或上帧未被看到的圆盘传入 0，直接采用目标半径。
float calculateSurfelRadius(vec3 worldPosition, float previousRadius) {
    const float targetRadiusPixels = 40.0; // 按全分辨率估算圆盘在屏幕上的半径。
    const float minRadius = 0.05;          // 靠近表面时限制圆盘密度，单位为世界空间长度。
    vec3 offset = worldPosition - eye.xyz;

    // |P[1][1]| 是垂直半视场角正切的倒数。用相机距离估算该处一个像素的世界尺寸。
    float pixelSize = 2.0 * length(offset) / (abs(P[1][1]) * viewportSize.y);
    // 中心区上限为半格（0.75）。外区在面内的格宽为 2 * depth / resolution，取其一半。
    float depth = max(0.5 * surfelGridWidth, surfelGridDepth(offset));
    float maxRadius = depth / float(surfelGridResolution);
    float target = clamp(targetRadiusPixels * pixelSize, minRadius, maxRadius);

    if (previousRadius <= 0.0) return target;
    // 可见圆盘每帧向目标靠近 10%。相机从远处跳到近处时立即遵守新的网格上限。
    return min(mix(previousRadius, target, 0.1), maxRadius);
}

// 休眠盘的目标面积是普通盘的 16 倍，半径乘 4。仍受所在网格的半格上限约束。
float sleepingSurfelRadius(vec3 position) {
    float depth = max(0.5 * surfelGridWidth, surfelGridDepth(position - eye.xyz));
    float maxRadius = depth / float(surfelGridResolution);
    return min(4.0 * calculateSurfelRadius(position, 0.0), maxRadius);
}

// 把面内投影坐标 [-1, 1] 映射到格号 [0, 63]。内部边界用 ceil 再减 1，归入较小的格号。
ivec2 surfelFaceCell(vec2 projected) {
    ivec2 uv = ivec2(ceil(projected * (0.5 * surfelGridResolution))) + surfelGridResolution / 2 - 1;
    return clamp(uv, ivec2(0), ivec2(surfelGridResolution - 1));
}

// 查询一个点所在的格子。圆盘有半径，跨格时由 surfel_grid_visit.glsl 枚举多个格子。
// 中心区返回 (x, y, z, 0)，外区返回 (layer, u, v, region)。region = -1 表示超出网格。
ivec4 surfelGridCell(vec3 worldPosition, vec3 cameraPosition) {
    // 只平移原点到相机，保留世界坐标轴方向。相机原地转向时，网格不跟着旋转。
    vec3 p = worldPosition - cameraPosition;
    vec3 a = abs(p);
    // 用三个轴中最大的绝对偏移量判定立方体范围。这里的 depth 与相机朝向无关。
    float depth = surfelGridDepth(p);
    const float halfWidth = 0.5 * surfelGridWidth;
    const float spacing = surfelGridWidth / float(surfelGridResolution);
    if (depth <= halfWidth) {
        // 从立方体最小角开始编号，每格宽 96 / 64 = 1.5。
        // 例：世界 X = 5，相机 X = 3，得到相对 X = 2，格号为 floor((2 + 48) / 1.5) = 33。
        precise vec3 fromMin = p + halfWidth;
        ivec3 xyz = ivec3(floor(fromMin / spacing));
        // 正边界也属于中心区，应落在最后一格。
        return ivec4(clamp(xyz, ivec3(0), ivec3(surfelGridResolution - 1)), 0);
    }

    // 外区选绝对偏移量最大的轴作为主轴，平局时按 X、Y、Z 的顺序选取。
    // 例如 p = (51, 12, -6) 落在 +X 区，剩下的 Y、Z 用于确定面内位置。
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
    // 除以带符号的主轴坐标，得到面内投影。每层都是 64×64 格，越远每格覆盖的范围越大。
    ivec2 uv = surfelFaceCell(transverse / p[axis]);

    // 从中心区边界向外累加层厚。第 0 层到 49.5，第 1 层到 51.45，所以上例的 51 落在第 1 层。
    float layerEnd = halfWidth;
    float thickness = spacing;
    for (int layer = 0; layer < surfelGridLayers; ++layer) {
        layerEnd += thickness;
        if (depth < layerEnd) return ivec4(layer, uv, region);
        thickness *= surfelGridGrowth;
    }
    return ivec4(-1);
}

// 将格子坐标展开为 cells[] 的一维下标。再通过 cells[index].offset 找到 cellToSurfel 中的 ID。
uint surfelGridIndex(ivec4 cell) {
    const int n = surfelGridResolution;
    if (cell.w < 0) return invalidSurfelCell;
    // 中心区排在最前面。沿 X 移一格下标加 1，沿 Y 加 n，沿 Z 加 n²。
    if (cell.w == 0) return uint(cell.x + n * (cell.y + n * cell.z));
    // 外区跳过中心的 n³ 格，再按面、层、U、V 排列。cell.x 在外区表示层号。
    int faceLayer = (cell.w - 1) * surfelGridLayers + cell.x;
    return uint(n * n * n + (faceLayer * n + cell.y) * n + cell.z);
}
