// 每个圆盘的滤波历史占 32 字节。长期均值直接使用 Surfel.indirectDiffuse。
struct MsmeHistory {
    vec3 shortMean;      // 最近的平均光照
    float vbbr;          // 噪声相对亮度越大，越要减小新样本的权重
    vec3 variance;       // 每个颜色通道的光照方差
    float inconsistency; // 长短期均值的差异是否持续存在
};

// 与 CPU 端 Surfel 的 80 字节 std430 布局对应，所有 Pass 共用同一份定义。
struct Surfel {
    vec3 position;
    float radius;
    vec3 normal;
    float skyVisibility; // [0,1] 的环境可见度。复用槽位时由 Generate 清零。
    vec3 indirectDiffuse; // 线性 RGB，多次反弹的总和，尚未乘接收面的材质颜色。
    uint nextDiffuseSample; // 每个圆盘独立的 R2 采样游标，使用原来偏移 44 处的填充空间。
    MsmeHistory msmeHistory; // 从第 48 字节偏移处开始，随圆盘一起回收和重建。
};

// 本帧追踪结果，按圆盘 ID 索引。Ray 写完所有活跃槽位后，Integrate 只读这份快照。
struct SurfelRayResult {
    vec3 diffuse; // 当前圆盘所有路径的平均值，尚未经过空间或时间滤波。
    uint history; // 上一次追踪后保留的有效历史帧数，重置或复用 ID 时为 0。
    vec3 previousDiffuse; // 上一帧经过 MSME 滤波的长期均值。history 为 0 时不能供邻盘使用。
    float padding; // std430 数组步长为 32 字节。
};

// 与 CPU 端 SurfelRecycleInfo 一一对应。Generate 标记，下一帧 Update 消费可见和过密标记。
struct SurfelRecycleInfo {
    uint life;          // 剩余寿命。被看到时恢复到上限，未被看到时每次 Update 减 1。
    uint frame;         // 这个圆盘自创建以来经历的 Update 次数，最多记到 65535。
    uint status;        // 多个标记共用一个 uint，每个标记占一个二进制位。
    uint lastSeenFrame; // 最近一次被看到时的 generationFrame，创建时记为当前帧。
    uint cacheReferences; // 本帧参与反弹缓存的次数。Ray 累加，下一次 Update 消费并清零。
};
const uint surfelMaxLife = 1200u;
const uint sleepingMaxLife = 60u;
const uint sleepingRefThreshold = 32u;

// RenderDoc 中的 status 对照表（只列低 8 位，各标记可以按位或组合）
// 十六进制  十进制  二进制       含义
//   0x00      0    0000 0000   无标记
//   0x01      1    0000 0001   射线命中点生成的休眠圆盘
//   0x02      2    0000 0010   被看到，包括本帧新生成的圆盘
//   0x03      3    0000 0011   休眠圆盘被屏幕看到，下一次 Update 唤醒
//   0x04      4    0000 0100   新圆盘继承了光照，保留到首次 Integrate
//   0x06      6    0000 0110   刚生成，既被看到又继承了光照
//   0x08      8    0000 1000   因局部过密被选中，等待回收
//   0x0A     10    0000 1010   被看到且过密，下一次 Update 仍会回收
const uint surfelSleeping = 0x01u;    // 第 0 位。只供反弹缓存查询，唤醒后参与屏幕插值。
const uint surfelSeen = 0x02u;        // 第 1 位（从最低位 0 开始计数）
const uint surfelInherited = 0x04u;   // 第 2 位。有效的黑色也能继承，不能用亮度判断。
const uint surfelOvercrowded = 0x08u; // 第 3 位

// Ray 只登记命中点，Generate 在本帧最后分配 ID，避免追踪中途修改活跃名单。
struct SleepingRequest {
    vec3 position;
    uint cellIndex; // 射线命中点所在的格子，便于在 RenderDoc 中核对每格的新增数。
    vec3 normal;
};

// lowbias32：打散编号和帧号，生成与 GPU 线程执行顺序无关的伪随机数。
uint hash32(uint x) {
    x = (x ^ (x >> 16)) * 0x7feb352du;
    x = (x ^ (x >> 15)) * 0x846ca68bu;
    return x ^ (x >> 16);
}

float random01(uint seed) {
    return float(hash32(seed) >> 8) / 16777216.0;
}

// 建表与覆盖度查询共用同一份格子布局。
struct CellInfo {//每个格子的信息offset 和 count
//例如cell 0 offset=0 count=4
//cell 1 offset=4 count=2 等等
//利用这个我们Cellinfo去填写cellToSurfel数据 再下一个fill pass
    uint offset;
    uint count;
};
