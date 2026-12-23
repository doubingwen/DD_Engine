// 每个圆盘独占 4×4 个方向格。低 16 位是未做 PDF 补偿的平均亮度，高 16 位是样本权重。
// 以余弦采样的 (u,v) 分格，每格原本的概率都是 1/16，与八面体方向深度图分开。
layout(set = 0, binding = 14, std430) buffer Guiding {
    uint guideHistory[];
};
const uint guideMinRays = 16u;
const float guideFraction = 0.5; // 保留一半余弦采样概率，暗处也有机会发现新的光照。

// 前四个线程各读一行，让本盘最多 64 条路径共用同一份亮度表。
shared vec4 guideRows[surfelsPerGroup * surfelGuideSide];
shared float guideRowSums[surfelsPerGroup * surfelGuideSide];

uint guideRowBase() {
    return (gl_LocalInvocationIndex / surfelRayTeamSize) * surfelGuideSide;
}

void prepareGuide(uint id, uint lane, uint rayCount, uint history) {
    if (lane >= surfelGuideSide || rayCount < guideMinRays || history == 0u) return;
    uint first = id * surfelGuideCells + lane * surfelGuideSide;
    vec4 row;
    bool complete = true;
    for (uint x = 0u; x < surfelGuideSide; ++x) {
        vec2 entry = unpackHalf2x16(guideHistory[first + x]);
        row[x] = entry.x;
        if (entry.y == 0.0) complete = false;
    }
    uint index = guideRowBase() + lane;
    guideRows[index] = row;
    // 负数表示仍有未探索的方向，和已经采过但亮度为零的行区分开。
    guideRowSums[index] = complete ? dot(row, vec4(1.0)) : -1.0;
}

// 从一行或一列的 4 个权重中抽取一个区间，并把区间内的相对位置重新映射到 [0,1)。
uint selectGuideBand(vec4 weights, inout float u) {
    float left = weights.x + weights.y;
    float target = u * (left + weights.z + weights.w);
    uint band = target >= left ? 2u : 0u;
    if (band == 2u) target -= left;
    if (target >= weights[band]) {
        target -= weights[band];
        ++band;
    }
    u = clamp(target / weights[band], 0.0, 0.9999997);
    return band;
}

// 只读本盘上一帧的分布。返回原余弦 PDF / 实际混合 PDF，作用于整条路径的光照。
float guideSample(uint rayCount, uint history, inout vec2 uv, out float scale) {
    scale = 0.0;
    if (rayCount < guideMinRays || history == 0u) return 1.0;

    uint first = guideRowBase();
    vec4 rowSums = vec4(guideRowSums[first], guideRowSums[first + 1u],
                        guideRowSums[first + 2u], guideRowSums[first + 3u]);
    if (any(lessThan(rowSums, vec4(0.0)))) return 1.0;
    float total = dot(rowSums, vec4(1.0));
    if (total <= 1e-6) return 1.0;

    // 先按边缘分布选行，再按条件分布选列。两次都保留区间内偏移，避免射线只打格子中心。
    float base = (1.0 - guideFraction) / float(surfelGuideCells);
    scale = guideFraction / total;
    uint row = selectGuideBand(rowSums * scale + float(surfelGuideSide) * base, uv.y);
    vec4 probabilities = guideRows[first + row] * scale + base;
    uint column = selectGuideBand(probabilities, uv.x);
    uv = (vec2(column, row) + uv) / float(surfelGuideSide);
    // 选中格子的概率为 p，格内均匀。相对原分布的密度为 16p，余弦项与 π 相消。
    return 1.0 / (float(surfelGuideCells) * probabilities[column]);
}

// 灯面采样也需要知道半球路径选中同一方向的 PDF。逆变换回余弦采样的 (u,v)。
float guideDensity(vec3 localDir, float scale) {
    float u = clamp(1.0 - localDir.z * localDir.z, 0.0, 1.0);
    float v = u > 0.0 ? fract(atan(localDir.y, localDir.x) / 6.28318530718) : 0.0;
    uvec2 cell = min(uvec2(vec2(u, v) * float(surfelGuideSide)), uvec2(surfelGuideSide - 1));
    float value = guideRows[guideRowBase() + cell.y][cell.x];
    return 1.0 - guideFraction + float(surfelGuideCells) * scale * value;
}

// 临时样本由追踪线程写入，在 Ray 的组内屏障后按方向格归约。
struct GuideSample {
    uint cell;
    float luminance;
};
shared GuideSample guideSamples[surfelsPerGroup * maxPathsPerSurfel];

void storeGuideSample(uint sampleSlot, vec2 uv, vec3 radiance) {
    uvec2 xy = uvec2(uv * float(surfelGuideSide));
    float luminance = dot(radiance, vec3(0.2126, 0.7152, 0.0722));
    guideSamples[sampleSlot] = GuideSample(xy.y * surfelGuideSide + xy.x, clamp(luminance, 0.0, 65504.0));
}

// 8 个线程各管两个格子，无需原子操作。射线离开场景时也记录环境光，包括亮度为零的样本。
void updateGuide(uint id, uint lane, uint sampleBase, uint rayCount, bool reset) {
    for (uint cell = lane; cell < surfelGuideCells; cell += surfelRayTeamSize) {
        float sum = 0.0;
        float count = 0.0;
        for (uint i = 0u; i < rayCount; ++i) {
            GuideSample s = guideSamples[sampleBase + i];
            if (s.cell != cell) continue;
            sum += s.luminance;
            count += 1.0;
        }
        if (count == 0.0 && !reset) continue;
        uint index = id * surfelGuideCells + cell;
        // ID 复用或重置历史时，连本帧未采到的格子也要覆盖。
        vec2 old = reset ? vec2(0.0) : unpackHalf2x16(guideHistory[index]);
        float weight = old.y + count;
        float mean = (old.x * old.y + sum) / max(weight, 1.0);
        guideHistory[index] = packHalf2x16(vec2(mean, min(weight, 32.0)));
    }
}
