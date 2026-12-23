# DD_Engine

DD_Engine 是一个用 **C++20 和 Vulkan 1.3** 编写的实时渲染引擎。项目目前聚焦 **Surfel 全局光照（GI）**，用光线追踪计算光在物体表面之间的反弹，让阳光照不到的地方也能呈现周围环境的明暗和颜色。

![DD_Engine 渲染的 Bistro 街道，阳光照亮左侧建筑，右侧餐厅位于阴影中](docs/screenshots/bistro-street.png)

*Amazon Lumberyard Bistro 街景。本文图片均为 DD_Engine 在 GeForce RTX 5080 上运行时截取的 1280 × 720 画面。*

[光照对比](#光照对比) · [Surfel GI](#surfel-gi) · [调试视图](#调试视图) · [代码框架](#代码框架) · [GI Pass 顺序](#surfel-gi-pass-顺序) · [运行示例](#运行示例) · [参考资料](#参考资料)

## 光照对比

每组使用相同的相机、材质和光源。左图在抓帧时跳过间接漫反射的合成，保留直接光、自发光和天空背景。右图是引擎正常运行的画面。

| 直接光 | 加入 Surfel GI |
| :---: | :---: |
| ![Living Room 直接光，阳光只照到地板和座椅的一小部分](docs/screenshots/living-room-direct.png) | ![Living Room 加入 GI，背光的沙发、墙面和天花板显现出来](docs/screenshots/living-room-gi.png) |
| ![Cornell Box 直接光，右墙和顶面处于阴影中](docs/screenshots/cornell-direct.png) | ![Cornell Box 加入 GI，白色箱体和地面出现红绿色反射](docs/screenshots/cornell-gi.png) |
| ![Bistro 餐厅直接光，桌下和吧台附近阴影较深](docs/screenshots/bistro-interior-direct.png) | ![Bistro 餐厅加入 GI，木椅、桌下地板和吧台显出更多细节](docs/screenshots/bistro-interior-gi.png) |

- **Living Room**　从窗户照进来的阳光只落在几处表面，反射光却能照亮背对窗户的沙发。
- **Cornell Box**　观察高箱子的左侧和矮箱子的右侧。白色表面接收到两侧墙壁反射的光，分别染上红色和绿色。
- **Bistro 餐厅**　留意前景的椅背和桌下的地板。间接光让暗处的木纹更清楚，椅脚附近仍保留阴影。

## Surfel GI

一面墙可能占据几十万个像素，但相邻位置接收到的光往往很接近。DD_Engine 在墙面上放置一组小圆盘，每个圆盘代表一小块表面，记录世界坐标、法线、半径和光照。这样的圆盘称为 **Surfel（表面元）**。附近的像素可以共用它们计算出的间接光。

1. **布置圆盘**　从 G-Buffer 还原可见表面的位置和法线，用空间网格查找附近的圆盘。覆盖不足时补点，过密或长期未使用的圆盘会被回收。相机靠近表面时，圆盘半径随之缩小，以保留局部细节。
2. **追踪反射光**　通过 Vulkan Ray Query 从圆盘向外发射射线，采样天空、光源和其他表面反射的光。引擎按需分配射线，后续反弹遇到可靠的圆盘缓存时可以复用已有结果。
3. **积累与共享**　每个圆盘用 MSME 滤波器积累多帧采样，也能与附近朝向相近的圆盘共享光照。新圆盘可以继承邻居的光照，减少刚进入视野时的明暗突变。
4. **合成画面**　对每个可见表面插值附近圆盘的光照，再结合材质颜色、金属度和环境遮蔽，与直接光、自发光合成最终画面。

### 多次反弹

在 Cornell Box 中按 `B` 单独观察间接光，再按 `1` 或 `6` 调整反弹上限。对比两张图的后墙和天花板，可以看到光经过多次反射后，红绿两色扩散到了更远的位置。

| 反弹上限设为 1 | 反弹上限设为 6 |
| :---: | :---: |
| ![最多反弹一次，箱体侧面已有少量染色，后墙偏暗](docs/screenshots/cornell-bounce-1.png) | ![最多反弹六次，红绿墙面的颜色扩散到箱体、后墙和顶面](docs/screenshots/cornell-bounce-6.png) |

数字键设置的是普通圆盘的反弹上限。即使设为 6，射线也可能在第一跳就到达天空，或在命中表面后复用已有的光照缓存，提前结束追踪。

## 调试视图

下面六张图取自 Bistro 的同一个街角。可以沿着咖啡馆的雨棚、门口和路边的蓝色摩托车，观察圆盘如何还原出连续的光照。

| `V` · 圆盘分布 | `R` · 每个圆盘的天空可见度 |
| :---: | :---: |
| ![V 视图，不同颜色标识铺在建筑、摩托车与路面上的圆盘](docs/screenshots/bistro-surfels.png) | ![R 视图，露天路面上的圆盘比雨棚下的圆盘亮](docs/screenshots/bistro-sky-surfels.png) |
| 颜色区分圆盘编号，白点标出圆心，青色标记休眠圆盘。 | 圆盘越亮，表示从这里向外发出的射线中，能直接到达天空的比例越高。 |
| **`G` · 插值后的天空可见度** | **`B` · 间接漫反射** |
| ![G 视图，插值后能看清雨棚和建筑对天空的遮挡](docs/screenshots/bistro-sky-gather.png) | ![B 视图，展示雨棚反射的红光和店内传出的间接光](docs/screenshots/bistro-indirect.png) |
| 将附近圆盘的可见度插值到表面。街道开阔处较亮，店内更暗。 | 单独显示间接光，尚未乘上接收表面的材质颜色。为看清暗部，这个视图会提亮并压缩亮度范围。 |
| **直接光** | **加入 Surfel GI** |
| ![街角直接光，店面和摩托车背光面接近黑色](docs/screenshots/bistro-corner-direct.png) | ![街角最终画面，阴影中可见店面、摩托车和路边招牌](docs/screenshots/bistro-corner-gi.png) |

再次按下当前视图的按键即可回到正常画面。天空可见度用于检查遮挡，间接光还包含其他表面反射过来的光，因此 `G` 里很暗的店内，在 `B` 里仍然可以有光。

## 渲染功能

- **场景与材质**　加载静态 glTF、GLB 和基础 OBJ 模型，支持多材质、法线贴图和自发光。
- **渲染管线**　不透明物体使用延迟渲染，玻璃等透明物体使用前向渲染。结合运动向量进行时域抗锯齿（TAA）。
- **光照与阴影**　支持基于物理的着色（PBR）、方向光、点光源、聚光灯、级联阴影和 HDR 环境照明。

## 代码框架

[Sandbox](apps/sandbox/src/main.cpp) 是程序入口。`populateScene()` 加载模型、设置相机和光源、创建圆盘池。进入主循环后，Sandbox 每帧处理输入，更新相机并调用 `SceneRenderer::draw()`。

![DD_Engine 模块关系图，Sandbox 使用平台、渲染器和 Vulkan 模块，Scene 为 SceneRenderer 提供场景数据](docs/diagrams/architecture.svg)

场景数据和渲染流程分开管理。[Scene](engine/renderer/include/dd/renderer/scene.h) 持有物体、相机、光源和跨帧保留的 [SurfelPool](engine/renderer/include/dd/renderer/gi/surfel_pool.h)。[SceneRenderer](engine/renderer/include/dd/renderer/scene_renderer.h) 引用场景，管理两套在途帧资源，调度各个 Pass。局部光阴影与 GI 通过 [SceneRayTracing](engine/renderer/include/dd/renderer/scene_ray_tracing.h) 共享场景加速结构。

### 一帧如何绘制

`draw()` 取得交换链图像后，调用 [`recordCommands()`](engine/renderer/src/scene_renderer.cpp#L165) 录制命令。主画面按以下顺序调用各个 Pass，随后提交命令并呈现画面。

[`ShadowPass`](engine/renderer/src/passes/shadow_pass.cpp) → [`GeometryPass`](engine/renderer/src/passes/geometry_pass.cpp) → **[`SurfelGI::record()`](engine/renderer/src/gi/surfel_gi.cpp#L66)** → [`LightingPass`](engine/renderer/src/passes/lighting_pass.cpp) → [`TransparentPass`](engine/renderer/src/passes/transparent_pass.cpp) → [`TAAPass`](engine/renderer/src/passes/taa_pass.cpp)（可选）

## Surfel GI Pass 顺序

主渲染器每帧调用一次 `SurfelGI::record()`，传入 G-Buffer 的深度与法线、相机和光照数据。下图展开这次调用。实线表示本帧的命令录制顺序，虚线表示圆盘池把数据带到下一帧。

![Surfel GI 先更新圆盘和构建网格，主画面与 B 再追踪射线并积分，R 和 G 仅追踪天空，V 跳过追踪。各路径最后都执行圆盘生成](docs/diagrams/surfel-gi.svg)

**为什么最后才生成圆盘？** 主画面先用已有圆盘[构建网格](engine/renderer/src/gi/surfel_grid_build_pass.cpp)、[追踪射线](engine/renderer/src/gi/surfel_ray_pass.cpp)并[更新光照](engine/renderer/src/gi/surfel_integrate_pass.cpp)。到了[生成阶段](engine/renderer/src/gi/surfel_generation_pass.cpp)，同一次邻居查询就能完成两件事，既能插值出当前表面的间接光，也能判断哪里还缺圆盘。新圆盘从下一帧的[更新阶段](engine/renderer/src/gi/surfel_update_pass.cpp)开始参与建表和追踪。

主画面把宽高各减半的间接光图交给 `LightingPass` 上采样并合成。切换到[调试视图](#调试视图)后，仍会绘制 G-Buffer，但会跳过阴影、光照合成、透明和 TAA。此时由 [`SurfelVisualizationPass`](engine/renderer/src/gi/surfel_visualization_pass.cpp) 直接绘制到交换链，`V/R` 读取圆盘池，`G/B` 读取插值图。

## 运行示例

在 Windows 上安装 Visual Studio 2026 的 C++ 工具链、CMake 4.2+ 和 Vulkan SDK。基础渲染需要支持 Vulkan 1.3 的显卡和驱动，完整的 Surfel GI 还需要 Ray Query 和材质纹理索引支持。

在仓库根目录用 PowerShell 构建并启动默认场景 Living Room。

```powershell
cmake --preset vs2026
cmake --build --preset release
.\out\build\vs2026\apps\sandbox\Release\dd_sandbox.exe
```

要复现上面的反弹对比，启动仓库自带的 Cornell Box。

```powershell
.\out\build\vs2026\apps\sandbox\Release\dd_sandbox.exe .\assets\models\cornell_box\cornell_box.gltf
```

用 **WASD** 移动，按住鼠标右键拖动视角。切换反弹上限后，保持相机静止片刻，让间接光重新积累。

## 参考资料

### 实现参考

- [SurfelPlus 技术文章](https://wangruipeng.com/SurfelPlus/) · [SIGGRAPH 2025 海报论文](https://doi.org/10.1145/3721250.3742969)　介绍如何根据屏幕覆盖度生成、更新和回收圆盘，以及如何用空间网格查询邻居。
- [W298/SurfelGI](https://github.com/W298/SurfelGI) · [MIT 许可](third_party/SurfelGI/LICENSE)　项目参考了其中的自适应射线分配、圆盘间光照共享、方向深度、休眠圆盘和反弹缓存。

### 延伸阅读

- [Global Illumination Based on Surfels](https://advances.realtimerendering.com/s2021/SIGGRAPH%20Advances%202021%20-%20Surfel%20GI.pdf)（SIGGRAPH 2021）讲解如何把间接光缓存在表面上，跨像素、跨帧复用。
- [Shipping Dynamic Global Illumination in Frostbite](https://advances.realtimerendering.com/s2024/content/EA-GIBS2/Apers_Advances-s2024_Shipping-Dynamic-GI.pdf)（SIGGRAPH 2024）介绍 Frostbite 在实际游戏中处理动态全局光照的经验。
- [Hybrid Rendering for Real-Time Ray Tracing](https://link.springer.com/chapter/10.1007/978-1-4842-4427-2_25)（《Ray Tracing Gems》第 25 章）介绍混合光线追踪与多尺度均值估计，可对照项目的 [MSME 滤波笔记](docs/gi/MSME.md) 阅读。

[渲染管线源码](engine/renderer/src/scene_renderer.cpp) · [Surfel GI 源码](engine/renderer/src/gi) · [实现与调试详解（存档）](https://github.com/doubingwen/DD_Engine/blob/ff0e10867fa1e02f58fd72c991cbd19ad469599b/README.md)

## 场景与资源

- [Living Room](assets/models/living_room/CREDITS.md) 由 Jay-Artist 创作，使用 NVIDIA 改编版，按 [CC BY 3.0](https://creativecommons.org/licenses/by/3.0/) 授权。项目调整了朝向和相机。
- [Cornell Box](assets/models/cornell_box/CREDITS.md) 来自 NVIDIA RTXGI-Assets，使用引擎的方向光和 HDR 天空。
- [Amazon Lumberyard Bistro](https://developer.nvidia.com/orca/amazon-lumberyard-bistro) 来自 Amazon Lumberyard 与 NVIDIA ORCA，按 [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) 授权。场景需单独下载，[转换脚本](tools/prepare_bistro.py) 将室内外模型合并为 glTF，并调整材质和灯光。
- HDR 天空使用 Poly Haven 的 [Overcast Soil (Pure Sky)](https://polyhaven.com/a/overcast_soil_puresky)。
