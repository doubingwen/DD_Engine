// 与 CPU 端 Surfel 的 32 字节 std430 布局对应。
struct Surfel {
    vec3 position;
    float radius;
    vec3 normal;
    float padding;
};

// 建表与覆盖度查询共用同一份格子布局。
struct CellInfo {//每个格子的信息offset 和 count
//例如cell 0 offset=0 count=4
//cell 1 offset=4 count=2 等等
//利用这个我们Cellinfo去填写cellToSurfel数据 再下一个fill pass
    uint offset;
    uint count;
};
