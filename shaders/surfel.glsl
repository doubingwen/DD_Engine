// 与 CPU 端 Surfel 的 48 字节 std430 布局对应。
struct Surfel {
    vec3 position;
    float radius;
    vec3 normal;
    float skyVisibility; // [0,1] 的环境可见度。复用槽位时由 Generate 清零。
    vec3 indirectDiffuse; // 线性 RGB，多次反弹的总和，尚未乘接收面的材质颜色。
};

// 与 CPU 端 SurfelRecycleInfo 一一对应。Generate 标记，下一帧 Update 读取并清除标记。
struct SurfelRecycleInfo {
    uint life;          // 剩余寿命。被看到时恢复到上限，未被看到时每次 Update 减 1。
    uint frame;         // 这个圆盘自创建以来经历的 Update 次数，最多记到 65535。
    uint status;        // 多个标记共用一个 uint，每个标记占一个二进制位。
    uint lastSeenFrame; // 最近一次被看到时的 generationFrame，创建时记为当前帧。
};
const uint surfelMaxLife = 1200u;

// RenderDoc 中的 status 对照表（只列低 8 位，0x01 和 0x04 暂未使用）
// 十六进制  十进制  二进制       含义
//   0x00      0    0000 0000   无标记，Update 处理完后也会清为此值
//   0x02      2    0000 0010   被看到，包括本帧新生成的圆盘
//   0x08      8    0000 1000   因局部过密被选中，等待回收
//   0x0A     10    0000 1010   两个标记同时存在，下一次 Update 仍会回收
const uint surfelSeen = 0x02u;        // 第 1 位（从最低位 0 开始计数）
const uint surfelOvercrowded = 0x08u; // 第 3 位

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
