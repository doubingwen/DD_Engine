// 与 CPU 端 Surfel 的 32 字节 std430 布局对应。
struct Surfel {
    vec3 position;
    float radius;
    vec3 normal;
    float padding;
};
