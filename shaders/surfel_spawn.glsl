// 屏幕补点和射线补点共用同一个池。两个 Dispatch 之间有屏障，屏幕补点先取 ID。
layout(set = 0, binding = 0, std430) buffer Count { uint aliveCount; };
layout(set = 0, binding = 1, std430) buffer Geometry { Surfel surfels[]; };
layout(set = 0, binding = 2, std430) writeonly buffer Active { uint alive[]; };
layout(set = 0, binding = 3, std430) readonly buffer Free { uint dead[]; };
layout(set = 0, binding = 4, std430) buffer Recycle { SurfelRecycleInfo recycleInfo[]; };

void spawnSurfel(vec3 position, vec3 normal, float radius, vec3 initialLight, SurfelRecycleInfo info) {
    uint capacity = uint(dead.length());
    // 给屏幕内的新区域预留至少 20% 的空间。普通圆盘可以继续用满整个池。
    uint limit = (info.status & surfelSleeping) != 0u ? capacity * 4u / 5u : capacity;
    uint activeIndex = atomicAdd(aliveCount, 1u);
    if (activeIndex >= limit) {
        atomicAdd(aliveCount, -1u);
        return;
    }
    uint id = dead[capacity - 1u - activeIndex];
    // 复用同一个 ID 时，旧槽位的天空可见度、采样序号、方差等都要重新初始化。
    MsmeHistory history = MsmeHistory(initialLight, 0.0, vec3(0.0), 0.0);
    surfels[id] = Surfel(position, radius, normal, 0.0, initialLight, 0u, history);
    recycleInfo[id] = info;
    alive[activeIndex] = id;
}
