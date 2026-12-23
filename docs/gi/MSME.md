# 一、MSME 算法原理

MSME 全称 **Multi-Scale Mean Estimator（多尺度均值估计器）**。

它是一种自适应的时间滤波算法。在我们的 Surfel GI 中，每个圆盘都会根据自己过去采到的光照，决定这一帧应该给新结果多大的权重。

## 1. 为什么需要 MSME？

为了看清时间滤波的作用，前两节先假设一个圆盘每帧发射 4 条主射线，只用自己的采样结果更新光照。实际项目会按方差[动态分配路径](../../shaders/surfel_ray_allocate.comp)，还会利用邻盘上一帧的滤波结果。第三节再讲二者怎样与 MSME 配合。

```text
                 灯具
                  💡

          ↖    ↑    ↗    ↗
            \  |   /   /
             \ |  /  /
               ●
────────────────────────── 墙面
              圆盘
```

相机没动，灯也没动。这个圆盘每帧算出来的光照会一样吗？

我们每帧采样的方向都在变。有时光线打到灯具，有时 4 条光线都打到了比较暗的墙面。

假设这个位置的真实光照强度为 0.5。为了方便理解，下面先用一个数表示光照，实际着色器计算的是 RGB。

| 帧数 | 4 条路径的平均光照 |
| --- | ---: |
| 第 1 帧 | 0.48 |
| 第 2 帧 | 0.51 |
| 第 3 帧 | 0.49 |
| **第 4 帧** | **0.02** |
| 第 5 帧 | 0.52 |
| **第 6 帧** | **2.80** |
| 第 7 帧 | 0.47 |
| 第 8 帧 | 0.51 |

第 4 帧可能刚好没采到灯光，第 6 帧可能直接命中了很亮的灯具。

如果把每帧的结果直接用来渲染，这个圆盘就会忽明忽暗。又因为一个圆盘会影响附近很多像素，我们在墙面上看到的就是一块一块的明暗斑。

最容易想到的办法，就是把前几帧算出来的光照也利用起来。

## 2. 普通时间累积

我们以前的写法可以简化成一行。

```glsl
result = mix(mean, current, weight);
```

展开以后就是

```glsl
result = mean * (1.0 - weight) + current * weight;
```

| 变量 | 含义 |
| --- | --- |
| `mean` | 上一帧保存下来的光照 |
| `current` | 当前帧 4 条路径的平均光照 |
| `weight` | 当前帧的结果占多大比例 |
| `result` | 这一帧输出的光照，也会保存下来供下一帧使用 |

假设历史光照是 0.5，这一帧没有采到光，`current = 0`。我们给当前帧 10% 的权重。

```text
result = 0.5 × 0.9 + 0 × 0.1
       = 0.45
```

虽然这一帧采到了 0，最终显示的光照仍然是 0.45。这样就减轻了一次采样落空带来的闪烁。

## 3. 那么，权重越小越好吗？

假设房间里只有一盏灯。关灯前光照为 1，关灯后每帧采到的光照都为 0。

这时我们当然希望画面尽快暗下来。用刚才的公式，分别尝试三种固定权重。

| 关灯后经过的帧数 | 权重 0.5 | 权重 0.1 | 权重 0.01 |
| --- | ---: | ---: | ---: |
| 0 | 1.000 | 1.000 | 1.000 |
| 1 | 0.500 | 0.900 | 0.990 |
| 5 | 0.031 | 0.590 | 0.951 |
| 10 | 0.001 | 0.349 | 0.904 |
| 30 | < 0.001 | 0.042 | 0.740 |
| 60 | < 0.001 | 0.002 | 0.547 |

看看最后一列。灯已经关了 60 帧，墙面却还保留着一半以上的亮度。

- **权重大**，关灯后暗得快，但偶尔没采到光时，画面也容易闪一下。
- **权重小**，画面更加稳定，但灯真的关掉以后，旧光照会保留很久。

现在问题就很明确了。**同样是这一帧采到了 0，怎么判断是刚好没采到灯，还是灯真的关了？**

这就是我们引入 MSME 的原因。

# 二、MSME 的核心思想

先想一个简单的办法。如果只暗了一帧，下一帧又恢复了，我们就少改一点。如果最近很多帧都变暗了，就让结果更快地暗下来。

为了知道“最近”和“过去”差了多少，每个圆盘同时保存两个平均值。

```text
              当前帧的光照 current
                       │
           ┌───────────┴───────────┐
           ↓                       ↓
    短期平均值 shortMean      长期平均值 mean
    最近采到的光有多亮         目前用于渲染的光有多亮
           │                       │
           └───────────┬───────────┘
                       ↓
          两者的差距和平时的波动相比有多大？
                       ↓
              决定长期均值更新多快
```

## 1. 短期平均值 shortMean

`shortMean` 用来观察最近的光照变化。圆盘积累了足够多的历史后，我们每帧给新结果 3% 的权重。

```glsl
shortMean = mix(shortMean, current, 0.03);
```

假设 `shortMean` 原来是 0.5，这一帧采到了 0.3。

```text
shortMean = 0.5 × 0.97 + 0.3 × 0.03
          = 0.494
```

只采到一次 0.3，短期均值从 0.5 降到了 0.494。如果接下来一直采到 0.3，短期均值才会逐渐接近 0.3。

## 2. 长期平均值 mean

`mean` 是圆盘最终交给后续渲染使用的光照。为了先看懂原理，暂时把高亮处理省略。

```glsl
mean = mix(mean, current, dynamicWeight);
```

平时光照稳定时，`mean` 更新得比较慢。假设灯光持续变暗，`shortMean` 先降下来，`mean` 还保留着以前较亮的结果。两者之间就出现了差距。

这个差距能直接决定新权重吗？我们来看两个圆盘。

## 3. 为什么还需要方差 variance？

假设圆盘 A 和圆盘 B 都在同一面墙上，前 5 帧的平均光照都是 0.5。到了第 6 帧，它们又恰好都采到了 0.3。

| 帧数 | 圆盘 A | 圆盘 B |
| --- | ---: | ---: |
| 第 1 帧 | 0.50 | 0.10 |
| 第 2 帧 | 0.51 | 0.90 |
| 第 3 帧 | 0.49 | 0.20 |
| 第 4 帧 | 0.50 | 0.80 |
| 第 5 帧 | 0.50 | 0.50 |
| **前 5 帧平均值** | **0.50** | **0.50** |
| **第 6 帧** | **0.30** | **0.30** |

### 圆盘 A

```text
0.50 → 0.51 → 0.49 → 0.50 → 0.50 → 0.30
                                     ↑
                               比平时暗了很多
```

前 5 帧始终在 0.49～0.51 之间波动。突然采到 0.3，就很值得留意。

如果后面几帧仍然在 0.3 附近，可能有物体挡住了光源。这时继续长时间保留原来的 0.5，墙面就会显得过亮。我们希望加快更新。

### 圆盘 B

```text
0.10 → 0.90 → 0.20 → 0.80 → 0.50 → 0.30
                                     ↑
                               仍在平时的范围内
```

这个圆盘平时采到的光就时多时少。现在采到了 0.3，下一帧完全可能又采到 0.8。

如果每次都给当前帧很大的权重，这块墙就会跟着采样结果一起闪。所以对 B 来说，先多保留一些历史光照更合理。

**A 和 B 都比原来的均值低了 0.2。区别在于，0.2 对 A 来说是一次很大的变化，对 B 来说却很常见。**

我们能从表格里看出这一点，着色器怎么知道呢？这就要计算方差。

## 4. 方差和标准差是怎么计算的？

用圆盘 A 的前 5 帧来算一次。先算平均值，再看每一帧偏离了平均值多少。

```text
平均值       0.50
每帧光照     0.50     0.51     0.49     0.50     0.50
减去均值     0       +0.01    -0.01     0        0
偏差的平方   0        0.0001   0.0001   0        0

方差 = (0 + 0.0001 + 0.0001 + 0 + 0) / 5
     = 0.00004
```

为什么要平方？如果直接相加，+0.01 和 −0.01 刚好抵消。平方以后，变亮和变暗都会计入波动。

把方差开平方，就得到了和光照单位相同的**标准差**。用同样的方法计算圆盘 B。

| 前 5 帧的统计结果 | 圆盘 A | 圆盘 B |
| --- | ---: | ---: |
| 平均值 | 0.50 | 0.50 |
| 方差 `variance` | 0.00004 | 0.10 |
| 标准差 `sigma` | 约 0.0063 | 约 0.3162 |

两个圆盘的平均值相同，标准差却相差了 50 倍。

## 5. MSME 如何判断光照变化有多明显？

刚才用第 6 帧的采样结果说明了为什么要考虑平时的波动。实际计算时，MSME 比较的是**上一帧留下的长期均值和本帧刚更新的短期均值**。短期均值更高，说明最近采到的光偏亮。短期均值更低，说明最近采到的光偏暗。取绝对值后，两种方向的变化都能影响更新速度。

为什么要除以标准差？同样相差 0.2，对平时很稳定的圆盘来说很大，对经常漏采灯光的圆盘来说却很常见。方差的单位是光照单位的平方，开平方得到的标准差才和均值差具有相同的单位。把两者相除，就能知道**这次偏离相当于这个圆盘平时波动的多少倍**。先看单个颜色通道。

```glsl
relativeDiff = abs(mean - shortMean) / sigma;
```

假设经过一段时间，两个圆盘的长短期均值都相差 0.2。为了方便心算，我们取下面这组数。

| 参数 | 圆盘 A | 圆盘 B |
| --- | ---: | ---: |
| 长期均值 `mean` | 0.50 | 0.50 |
| 短期均值 `shortMean` | 0.30 | 0.30 |
| 标准差 `sigma` | 0.01 | 0.50 |
| `relativeDiff` | 0.2 ÷ 0.01 = **20** | 0.2 ÷ 0.5 = **0.4** |

A 的差距达到了平时标准差的 20 倍，B 的差距只有 0.4 倍。相比 B，A 更有理由加快更新。这里的标准差估计的是每帧采样光照的波动，不能用这个比值直接算出光源发生变化的概率。

## 6. 差距超过一个标准差，就说明光源变了吗？

**不能这样判断。** 当 `relativeDiff = 1` 时，单通道的均值差恰好等于一个标准差。偶然命中一盏很亮的灯也可能让比值超过 1。反过来，物体刚刚挡住灯光时，短期均值还来不及明显下降，比值可能仍小于 1。

[我们的滤波器](../../shaders/surfel_msme.glsl#L24-L38)会用 `inconsistency` 平滑记录最近多帧的相对差距，再用 `vbbr` 根据噪声限制加速幅度。假设两个圆盘本帧的比值都恰好为 1，历史都已积累超过 256 帧，上一帧的 `vbbr` 都是 1，本次采样也没有超过高亮阈值。

| 之前的情况 | 上一帧的 `inconsistency` | 本帧更新后 | 当前采样在长期均值中的权重 |
| --- | ---: | ---: | ---: |
| 之前一直很稳定，这一帧才偏离 | 0 | 0.08 | 约 0.39% |
| 最近多帧都偏离约一个标准差 | 1 | 1 | 约 89.6% |

同样的差距可以得到完全不同的权重。**MSME 用差距的大小、持续性和采样噪声来决定长期均值更新多快。** 它没有用一个标准差作为开关，也无需判断变化具体来自光源、遮挡物还是间接反弹。

# 三、我们项目中添加的代码

先看一个圆盘从采样到显示的过程。

```text
SurfelRayPass
    │
    ├── 读上一帧的 MSME 方差，按圆盘 ID 写入 pathCount[id]
    └── 追踪这些路径，将本帧平均光照、历史帧数、上帧长期均值写入 results[id]
                         ↓
SurfelIntegratePass
    ├── 将本盘本帧的平均光照与邻盘上帧的长期均值按需混合，得到 current
    ├── 新盘首次追踪且继承有效时，将 current 和继承值各取一半
    ├── updateMsme() 通过 inout 更新 surfels[id].msmeHistory
    └── 将返回的长期均值保存到 surfels[id].indirectDiffuse
                         ↓
                  SurfelGenerate
             收集附近多个圆盘的光照，同时给新圆盘提供初值
                         ↓
              主画面或 B 间接光视图
```

[SurfelRayPass](../../engine/renderer/src/gi/surfel_ray_pass.cpp#L303-L380) 在主画面和 B 视图中执行两次计算调度。第一次[分配路径](../../shaders/surfel_ray_allocate.comp)，每个线程读取一个活跃圆盘的 `msmeHistory.variance`。第二次[追踪路径](../../shaders/surfel_ray.comp#L195-L256)，按圆盘 ID 取出刚分配的数量。

```glsl
float demand = clamp(length(variance) * 40.0, 0.0, 1.0);
return uint(mix(float(lower), float(upper), demand));
```

[普通盘的范围是 16～64 条，休眠盘是 1～4 条](../../shaders/surfel_ray_budget.h)。首次追踪或全局历史重置时直接取下限。假设普通盘的 RGB 方差向量长度为 0.0125，`demand = 0.5`，本帧就追踪 `16 + (64 − 16) × 0.5 = 40` 条主路径。长度达到 0.025 时就取上限 64 条。全场最多有 15 万个圆盘，**每帧最多 960 万条主路径**，实际条数为所有活跃圆盘的分配量之和，后续反弹和阴影射线另计。

每个工作组有 64 个线程，每 8 个线程合作处理一个圆盘。假设一个圆盘分到 64 条路径，线程 0 负责第 0、8、16、…、56 条，线程 7 负责第 7、15、23、…、63 条。每个线程把自己追踪的光照加起来，没分到路径的线程写零。组内同步后，圆盘的第 0 个线程将这 8 份结果相加，除以实际路径数，写入本帧的临时缓冲。

随后，[SurfelIntegratePass](../../engine/renderer/src/gi/surfel_integrate_pass.cpp) 用一个线程处理一个圆盘。上帧可见的普通盘可以利用邻盘的历史光照，休眠盘独立更新 MSME，唤醒时保留历史。即使 A 分到 16 条路径、B 分到 64 条路径，两个圆盘在这一帧也都只更新一次 MSME。

## 1. 每个圆盘需要保存什么？

[surfel.glsl 第 1～18 行](../../shaders/surfel.glsl#L1-L18) 定义了圆盘和它的历史数据。

```glsl
struct MsmeHistory {
    vec3 shortMean;
    float vbbr;
    vec3 variance;
    float inconsistency;
};
```

| 变量 | 作用 |
| --- | --- |
| `shortMean` | 保存最近的平均光照 |
| `vbbr` | 噪声相对亮度越大，这个系数通常越小 |
| `variance` | 记录输入 MSME 的光照在 RGB 三个通道上的波动，开启共享时包含邻盘的贡献 |
| `inconsistency` | 记录长短期均值的相对差距，连续偏离时逐渐升高 |

前面一直在讲 `mean`，为什么结构体里面没有它？

[Surfel](../../engine/renderer/include/dd/renderer/gi/surfel_pool.h#L12-L33) 已经用 `indirectDiffuse` 保存了长期平均光照。后面的 [Generate](../../shaders/surfel_generate.comp#L77-L95) 直接读取这个值，`msmeHistory` 只保存滤波需要的其余统计量。

## 2. 这两个结构体怎么关联？

假设分配路径时第 12 号线程读到 `alive[12] = 100`。它根据 100 号圆盘的方差算出 40 条路径，就写入 `pathCount[100] = 40`。追踪时负责第 12 个下标的 8 个线程同样读取 `alive[12]`，于是都知道自己负责 100 号圆盘。

```text
alive[12] = 100
    ↓
rayBudget.pathCount[100] = 40    set 0, binding 7
    ↓
results[100]                 追踪写入 binding 8，整合读取 binding 3
    ↓
surfels[100]                 set 0, binding 2
    ├── position, radius
    ├── normal, skyVisibility
    ├── indirectDiffuse      长期均值，偏移 32 字节
    ├── nextDiffuseSample    下一条路径的采样序号，偏移 44 字节
    └── msmeHistory          从偏移 48 字节开始
        ├── shortMean
        ├── vbbr
        ├── variance
        └── inconsistency
```

下一帧整理活跃列表后，负责这个圆盘的线程可能换了。只要圆盘还活着，它的 ID 仍然是 100，因此仍然可以找到自己的历史。

[SurfelPool 创建显存缓冲](../../engine/renderer/src/gi/surfel_pool.cpp#L17-L22)时按 `capacity × sizeof(Surfel)` 分配空间。[SurfelRayPass](../../engine/renderer/src/gi/surfel_ray_pass.cpp) 把这个缓冲绑定到 `set = 0, binding = 2`。一个圆盘占 80 字节，其中 32 字节用于 MSME。`surfels` 数组按 15 万个圆盘分配，共占 12 MB。

MSME 的 4.8 MB 历史空间随圆盘池一起分配。追踪的 `binding 7` 只存每个 ID 本帧的路径数，15 万个 `uint` 共占 0.6 MB。分配阶段每帧覆盖所有活跃 ID 的路径数。即使槽位中有旧值，非活跃 ID 也不会参与追踪。

## 3. 在哪里调用 MSME？

先[计算历史帧数](../../shaders/surfel_ray.comp#L45-L48)，再[并行追踪各条路径](../../shaders/surfel_ray.comp#L195-L256)，推进 R2 采样序号并为整合阶段保存一份快照。

```glsl
vec3 previousDiffuse = history > 0u ? surfels[id].indirectDiffuse : vec3(0.0);
results[id] = SurfelRayResult(sum.total / float(raysPerSurfel), history, previousDiffuse, 0.0);
```

[SurfelRayResult](../../shaders/surfel.glsl) 每项占 32 字节，15 万个槽位共需 4.8 MB。每个活跃 ID 只写一次。计算屏障保证追踪写完后，[整合阶段](../../shaders/surfel_integrate.comp)才开始读。

假设 A 要借用 B 的光照，而 B 同时也在更新自己的长期均值。如果 A 直接读取 `surfels[B].indirectDiffuse`，可能读到 B 刚刚写入的新值。现在 A 始终读取 `results[B].previousDiffuse`，所以无论哪个线程先写回，A 拿到的都是 **B 上一帧经过 MSME 滤波的光照**。

`sum.total` 包含沿途的自发光、反射的直接光、射线离开场景时的环境光，以及命中[反弹缓存](../../shaders/surfel_bounce_cache.glsl#L36-L94)时从邻盘读到的间接光。开启[射线引导](../../shaders/surfel_guiding.glsl)时，先按第一段方向的采样概率修正每条路径的 RGB，再加到 `sum.total`。方向亮度表单独存放原始亮度，MSME 只处理修正后的圆盘光照。Ray 读取邻盘上一帧的长期均值 `indirectDiffuse`。等本帧所有圆盘追踪完，Integrate 才做邻盘共享和 MSME 更新，写回新的长期均值。每条路径本帧实际发射的漫反射射线段数有上限，默认普通盘为 6 段，休眠盘为 12 段。缓存里还可能包含更早帧的反弹。

默认同时开启[俄罗斯轮盘赌和反弹缓存](../../shaders/surfel_bounce.glsl)。普通圆盘第 1、2 跳通过轮盘赌时沿原权重继续追踪，失败时先查缓存。第 3 跳起直接查缓存。命中缓存就结束这条路径，未命中则在上限内继续。假设分配了 16 条主路径，其中 12 条提前用缓存结束，`sum.total` 仍然除以 16，R2 采样序号也推进 16。

同一批射线还会将首跳距离的统计量写入[方向深度图集](../../shaders/surfel_depth.glsl)。每盘占 7×7 个纹素，内部 5×5 格记录不同方向的距离，外围一圈复制边缘数据，避免双线性过滤读到其他圆盘。整合和屏幕插值都会用它降低被遮挡邻盘的权重。

```glsl
SurfelRayResult target = results[id];
vec3 mean = surfels[id].indirectDiffuse;
vec3 current = target.diffuse;
if (sharingEnabled != 0u && recycleInfo[id].life == surfelMaxLife) {
    current = shareIrradiance(id, target);
    bool inherited = (recycleInfo[id].status & surfelInherited) != 0u;
    if (inherited && traceFrame != 0u)
        current = mix(mean, current, 0.5);
}
surfels[id].indirectDiffuse = updateMsme(current, mean, target.history, surfels[id].msmeHistory);
```

Update 给上一帧看到的普通圆盘续满寿命。开启共享时，这些圆盘在已有有效历史、方差大于零的情况下查询邻盘。可以提供历史光照的邻盘必须是有历史的普通盘。休眠盘独立积累光照，供反弹缓存查询。

假设墙上的 A 已有历史，本帧没采到光，亮度为 0。相邻的 B、C **上一帧的长期均值**都是 0.3，按距离、法线、离面高度和方向深度算出的权重各为 0.5。A 本帧的样本权重为 1，邻域平均就是 `(0 + 0.5 × 0.3 + 0.5 × 0.3) / (1 + 0.5 + 0.5) = 0.15`。

共享强度同样用上帧的 `clamp(length(variance) × 40, 0, 1)`。若强度为 0.6，A 传给 MSME 的亮度就是 `0 × 0.4 + 0.15 × 0.6 = 0.09`。没有合适邻居或按 H 关闭共享时，A 使用自己的原始结果。首次追踪时 `history == 0`，跳过邻盘平均，单独检查是否有可用的继承值。

| 传入的参数 | 在函数中的名字 | 含义 |
| --- | --- | --- |
| `current` | `current` | 经过可选的空间共享和首次继承混合后，本帧输入的光照 |
| `mean` | `mean` | 上一帧留下的长期均值，新圆盘可能存有继承值 |
| `target.history` | `history` | 当前设置下，这个圆盘已经积累的有效历史帧数 |
| `surfels[id].msmeHistory` | `data` | 当前圆盘的滤波统计量 |

这里有两处写回。`updateMsme()` 的返回值赋给 `indirectDiffuse`。最后一个参数用了 `inout`，函数返回时，更新后的 `data` 会写回 `surfels[id].msmeHistory`。

为什么 `age` 要减 1？新圆盘第一次追踪前已经执行过一次 [Update](../../shaders/surfel_update.comp#L57-L66)，此时 `age = 1`，但它还没有采过光，所以历史帧数应该是 0。再与 `traceFrame` 取较小值，确保追踪设置改变、`traceFrame` 归零时也能重新开始。

# 四、跟着 updateMsme() 算一帧

下面只看一个圆盘。假设它已经连续 320 帧采到 0.5，这一帧突然采到了 0。我们来看看最后写回圆盘的光照是多少。

## 1. 如果这是第一次采样

[第 4～9 行](../../shaders/surfel_msme.glsl#L4-L9)

```glsl
if (history == 0u) {
    data = MsmeHistory(current, 1.0, vec3(0.0), 1.0);
    return current;
}
```

[Generate 分配槽位时](../../shaders/surfel_spawn.glsl#L8-L23)会覆盖旧圆盘的数据。如果生成位置有可靠的邻盘光照，`indirectDiffuse` 和 `shortMean` 都写入这个初值，并将 `status` 的 `0x04` 位置 1。圆盘自己的采样历史仍是 0。

[第一次 Update](../../shaders/surfel_update.comp#L87-L92) 保留这个标记。[Integrate](../../shaders/surfel_integrate.comp#L78-L97) 先混合初值和首次采样结果，再调用上面的 `history == 0` 分支。假设本盘首次追踪的原始均值为 0.2，以下几种情况会得到不同的结果。

| 新圆盘的情况 | 输入 MSME 的 `current` |
| --- | ---: |
| 继承到 1.0 | (1.0 + 0.2) / 2 = 0.6 |
| 继承到有效的黑色 0.0 | (0.0 + 0.2) / 2 = 0.1 |
| 没有可用的邻盘 | 0.2 |
| 继承后改变光源，`traceFrame == 0` | 0.2 |

这就是单独用一个标记区分黑色和缺失样本的原因。`updateMsme()` 将 `current` 同时写入长、短期均值，方差从 0 开始，`vbbr` 和 `inconsistency` 初始为 1。第二次 Update 会清除继承标记，以后按正常的时间滤波公式更新。

[Generate](../../shaders/surfel_generate.comp) 对屏幕采样点计算覆盖度，低于 2.0 时可参与补点，高于 4.0 时可触发过密回收。屏幕插值还会给每盘的权重乘上 `smoothstep(0, 240, frame)`。第 120 帧这个系数为 0.5，第 240 帧达到 1。这个系数决定新盘和旧盘重叠时各自对画面的影响。MSME 从第一次追踪就开始更新，短期均值的混合系数下限依然是 0.03。

我们这个圆盘已经有 320 帧历史，继续往下执行。

## 2. 更新短期均值和方差

[第 11～22 行](../../shaders/surfel_msme.glsl#L11-L22)

```glsl
float runningWeight = 1.0 / float(history + 1u);
vec3 delta = current - data.shortMean;
data.shortMean = mix(data.shortMean, current, max(runningWeight, shortBlend));
vec3 delta2 = current - data.shortMean;
data.variance = mix(data.variance, delta * delta2, max(runningWeight, 0.5 * shortBlend));
vec3 sigma = sqrt(max(data.variance, vec3(1e-5)));
```

这里最容易混淆的是 `delta` 和 `delta2`。第一次减的是**更新前的短期均值**，第二次减的是**更新后的短期均值**。

现在 `runningWeight = 1/321`，比 `shortBlend = 0.03` 和它的一半 0.015 都小。代入本帧的值。

```text
delta      = 0 − 0.5                    = −0.5
shortMean  = 0.5 × 0.97 + 0 × 0.03     = 0.485
delta2     = 0 − 0.485                  = −0.485
variance   = 0 × 0.985 + 0.2425 × 0.015 = 0.0036375
sigma      = √0.0036375                 ≈ 0.060312
```

0.2425 从哪里来？就是 `delta × delta2 = (−0.5) × (−0.485)`。这次采样让均值往 0 移动了一点，所以第二个偏差比第一个小。把两者相乘，就把均值的移动也考虑进去了。

历史较短时，两个权重先采用 `1 / (history + 1)` 来逐次计算均值和方差。历史充足后，均值和方差分别以 3% 和 1.5% 的权重更新。这样每帧只要读取上一次的统计结果，无需把几百帧光照全部保存下来。

## 3. 这次变化需要加快更新吗？

[第 24～32 行](../../shaders/surfel_msme.glsl#L24-L32)

```glsl
float relativeDiff = dot(luma, abs(mean - data.shortMean) / sigma);
data.inconsistency = mix(data.inconsistency, relativeDiff, 0.08);
float change = relativeDiff * max(0.02, data.inconsistency - 0.2);
float catchUp = smoothstep(0.0, 1.0, change) * data.vbbr;
```

前面 320 帧都很稳定，旧的 `inconsistency` 已经接近 0，`vbbr` 接近 1。假设 RGB 三个通道的值相同，加权后的结果就和单通道一样。

```text
relativeDiff  = (0.5 − 0.485) / 0.060312  ≈ 0.249
inconsistency = 0 × 0.92 + 0.249 × 0.08   ≈ 0.020
change        = 0.249 × max(0.02, 0.020 − 0.2)
              ≈ 0.00498
catchUp       ≈ 0.000074
```

注意看第一行。**这一帧虽然采到了 0，参与比较的短期均值却是 0.485。** 它和长期均值只差 0.015，暂时还没有足够的理由大幅降低光照。

`catchUp` 用的是上一次保存的 `vbbr`。接下来才根据当前亮度和标准差更新 `vbbr`，留给下一帧使用。

## 4. 最终写回多少光照？

[第 34～38 行](../../shaders/surfel_msme.glsl#L34-L38)

```glsl
float baseWeight = max(runningWeight, 1.0 / 256.0);
float weight = max(baseWeight, catchUp);
vec3 limited = min(current, highThreshold);
return mix(mean, limited, weight) + (current - limited) * baseWeight;
```

这一帧 `current = 0`，没有超过高亮阈值，所以 `limited` 也是 0，最后一项等于 0。

```text
baseWeight = max(1/321, 1/256) = 1/256
weight     = max(1/256, 0.000074) = 1/256

最终光照 = 0.5 × (1 − 1/256) + 0 × 1/256
         = 0.498046875
```

也就是说，**圆盘偶尔一帧没采到光，最终光照只从 0.5 变到了约 0.498。**

那如果后面真的一直采到 0 呢？下面是给同一个滤波函数连续输入这些数值时，GPU 实际算出的结果。

| 后续采样情况 | 变化当帧 | 60 帧后 | 159 帧后 |
| --- | ---: | ---: | ---: |
| 保持 0.5 | 0.500 | 0.500 | 0.500 |
| 持续采到 0 | 0.498 | 0.163 | 0.060 |
| 持续采到 1.5 | 0.504 | 1.209 | 1.431 |
| 仅一帧采到 16，随后恢复 0.5 | 0.561 | 0.548 | 0.532 |

如果一直用固定权重 `1/256`，持续变暗这一行在 159 帧后仍有约 0.267。MSME 已经降到了约 0.060。随着短期均值持续下降，滤波器加快了更新。

> 这里直接给滤波函数输入测试数据，保留了历史。实际运行项目时，如果直接修改方向光参数，[SurfelRayPass](../../engine/renderer/src/gi/surfel_ray_pass.cpp#L303-L332) 会主动重置历史，下一次追踪直接采用本帧结果。

## 5. 最后一行为什么还要加一项？

回到最开始第 6 帧采到 2.80 的例子。这么亮的结果可能来自一次真实的灯具命中。如果把它全部截掉，房间就可能被算得偏暗。

我们在[更新短期均值之前](../../shaders/surfel_msme.glsl#L11-L15)，用旧短期均值加上 0.1 和 8 倍旧标准差，得到 `highThreshold`。

假设本帧采到 2.80，阈值是 0.80。

- 阈值以内的 0.80 参与 `mix`，使用动态权重 `weight`。
- 超出的 2.00 通过 `(current - limited) * baseWeight` 加回来，只使用基础权重。

这个处理和 [W298 的原始实现](https://github.com/W298/SurfelGI/blob/8361942f7d799632b32d37356b8057814456a8a2/RenderPasses/Surfel/SurfelGI/MultiscaleMeanEstimator.slang#L30-L76) 有所不同。即使一个圆盘发出 64 条主路径，也可能很少命中面积很小的光源。因此引擎保留了偶尔命中小灯具的贡献，同时限制它在加快更新时对画面的影响。代价是亮斑仍可能持续多帧。

---

<details>
<summary>附录 · 在 DD_Engine 中查看圆盘历史和 Bistro 实测结果</summary>

### 检查历史何时保留

| 操作 | 对历史的影响 |
| --- | --- |
| 主画面与 B 互切 | 共用间接光历史 |
| R 与 G 互切 | 共用天空可见度历史 |
| 在间接光和天空可见度之间切换，或从 V 返回 | 下次追踪重新初始化 |
| 改变反弹上限、方向光参数、环境图或环境强度 | 重新初始化全部活跃圆盘的对应历史 |
| 按 H 切换圆盘光照共享 | 重新积累漫反射历史，保留圆盘位置 |
| 按 Y 切换射线引导 | 重置漫反射与 TAA 历史，开启时重新收集每个盘的方向亮度 |
| 上限为 2～6 跳时按 C 切换反弹缓存或按 P 切换轮盘赌 | 重置漫反射与 TAA 历史，保留普通盘位置。关闭缓存释放仍在休眠的盘 |
| 圆盘回收，槽位 ID 再次分配 | 只初始化新圆盘自己的历史 |

对应代码在 [SurfelGI 的开关与视图切换](../../engine/renderer/src/gi/surfel_gi.cpp#L128)、[SurfelRayPass::record](../../engine/renderer/src/gi/surfel_ray_pass.cpp#L303-L380) 和 [resetHistory](../../engine/renderer/src/gi/surfel_ray_pass.h#L48)。

### 用 RenderDoc 跟踪一个圆盘

1. 按 **B**，固定相机观察室内墙面。等约 256 帧再抓帧，便于观察历史充足时的结果。
2. 在网格 Fill 之后、Generate 之前找到 [SurfelRayPass 的两次 vkCmdDispatch](../../engine/renderer/src/gi/surfel_ray_pass.cpp#L356-L374) 和紧接着的 [Integrate](../../engine/renderer/src/gi/surfel_integrate_pass.cpp#L28-L45)。第一次分配路径，第二次追踪，第三次整合。选中第二次，在 `set 0` 里确认 `binding 4` 是 TLAS，`binding 2` 是圆盘数组。
3. 在 `binding 0` 读取活跃数量 `aliveCount`。从 `binding 1` 的前 `aliveCount` 个 `uint` 中取出一个 `id`，到 `binding 7` 的字节偏移 `id × 4` 读取这个圆盘的本帧路径数。例如 100 号圆盘的路径数就在字节 400。
4. 打开 `binding 2`，每个圆盘的起始字节为 `id × 80`。例如 `id = 100`，从字节 8000 开始查看。长期均值在 8032，`nextDiffuseSample` 在 8044，`shortMean` 在 8048，`vbbr` 在 8060，`variance` 在 8064，`inconsistency` 在 8076。选一个历史连续的圆盘，比较追踪前后的 `nextDiffuseSample`，差值就是它本帧实际追踪的路径数。
5. 在追踪的 `binding 8` 或整合的 `binding 3` 查看字节偏移 `id × 32`。例如 100 号圆盘的本帧原始 RGB 在 3200，有效历史帧数在 3212，上一帧的长期 RGB 在 3216。历史帧数为 0 时，旧 RGB 会置零。选中整合完成后的事件，再看 `binding 2` 中更新后的长期均值和 MSME 统计量。
6. 对照 [B 视图着色器](../../shaders/surfel_gather.frag#L25-L30)。深蓝代表没有可用的插值样本。正常表面接近黑色则表示估计出的间接光很低。显示时还会做亮度映射，屏幕颜色与缓冲中的线性 RGB 数值不同。

### Bistro 固定视角实测（启用自适应分配前的 MSME 对照实验）

RTX 5080，窗口 2560 × 1440，间接光图 1280 × 720，最多反弹 3 次。两版每盘每帧都追踪 4 条路径。下表统计半分辨率间接光图中的有效像素，用线性 RGB 计算亮度 $Y=0.2126R+0.7152G+0.0722B$。

| 指标 | 原时间累积 | DD_Engine MSME |
| --- | ---: | ---: |
| 第 180 帧全图平均亮度 | 0.097049 | 0.096475 |
| 第 180 与 244 帧全图亮度平均绝对差 | 0.03937 | 0.01678 |
| 同两帧左墙区域的亮度平均绝对差 | 0.05661 | 0.02057 |
| 第 180 帧与每盘 64 条路径参考图的亮度平均绝对差 | 0.03609 | 0.03214 |

这次测试中，间隔 64 帧的全图亮度差下降约 **57%**，与高采样参考图的差距下降约 **11%**。两项指标要一起看。画面变化少，也可能是历史更新过慢，将错误的光照保留了下来。

参考图本身仍有采样误差。这里测的是固定视角下的一次结果，无法据此推断移动时的表现或 GPU 耗时。MSME 只能利用已采到的光，无法为长期没命中的灯具补出贡献，也无法填补缺少圆盘的区域。

</details>

[返回项目说明](../../README.md) · [查看完整的 updateMsme()](../../shaders/surfel_msme.glsl) · [W298/SurfelGI 许可](../../third_party/SurfelGI/LICENSE)
