# DD_Engine

DD_Engine 是一个用 C++20 和 Vulkan 1.3 编写的实时渲染引擎。Windows 上的 `dd_sandbox` 默认加载 Living Room，方便观察窗光在室内的漫反射。切换到 Cornell Box 可以观察红绿墙面的颜色渗透，切换到 Bistro 可以检查复杂建筑、透明窗玻璃和时域抗锯齿（TAA）。

## 一帧是怎样画出来的

从 [SceneRenderer::recordCommands](engine/renderer/src/scene_renderer.cpp) 可以看到完整的命令录制顺序。引擎使用 Vulkan 动态渲染、Synchronization 2 和两套帧资源。

| 顺序 | 渲染阶段 | 主要输入与输出 |
| --- | --- | --- |
| 1 | [ShadowPass](engine/renderer/src/passes/shadow_pass.cpp) | 从方向光视角绘制四级 CSM，每级写入深度图数组的一层，分辨率为 2048 × 2048。阴影覆盖相机前方 24 个场景单位，采样时使用 PCF 和级联边缘混合。 |
| 2 | [GeometryPass](engine/renderer/src/passes/geometry_pass.cpp) | 绘制不透明和 Alpha 裁剪部件，写入五个 GBuffer 颜色附件及相机深度。树叶等裁剪材质在几何和阴影阶段使用相同的透明度阈值。 |
| 3 | [Surfel GI](engine/renderer/src/gi/surfel_gi.cpp) | 更新圆盘并构建网格，按方差分配主路径，记录首跳深度。漫反射命中时抽取一盏解析光，离开场景时采样环境贴图。普通圆盘默认最多追踪 6 段，休眠圆盘用少量路径探索更远的表面。[Integrate](shaders/surfel_integrate.comp) 整合邻盘上一帧的光照并更新历史，[Generate](shaders/surfel_generate.comp) 将反弹光插值到半分辨率 RGBA16F 图。 |
| 4 | [LightingPass](engine/renderer/src/passes/lighting_pass.cpp) | 从 GBuffer 读取材质，逐灯计算方向光、点光源和聚光灯的 GGX 直接光照。天空按相机方向读取 HDR 环境图。表面从 set 0 的 binding 5 读取反弹光，按接收面的基础色、非金属比例和 AO 计算间接漫反射。保留材质自发光。 |
| 5 | [TransparentPass](engine/renderer/src/passes/transparent_pass.cpp) | 将 glTF 的 `BLEND` 部件按中心的视空间深度从远到近排序。玻璃复用同一组光源和阴影，用只读场景深度做遮挡测试，通过 Alpha 混合保留背景的间接光。 |
| 6 | [TAAPass](engine/renderer/src/passes/taa_pass.cpp) | 输入本帧 HDR 颜色、运动向量和上一帧历史图。通过重投影、深度检查与邻域颜色限制完成混合，同时写出显示颜色和下一帧历史图。关闭 TAA 时，光照和透明阶段直接写入交换链图像。 |

主画面不加常量环境光。场景未创建圆盘池、设备缺少射线查询或材质纹理索引能力、材质数量超过设备描述符限制时，[延迟光照](shaders/lighting.frag) 仍能绘制 HDR 背景，模型表面仅使用直接光与材质自发光。首帧或新露出的表面可能还没有圆盘样本，这些位置的间接光按零处理。

用 RenderDoc 检查透明混合时，可以在延迟光照的全屏 Draw 和 TAA 的全屏 Draw 之间找玻璃的 `vkCmdDrawIndexed`。选中该事件，颜色附件中已经有不透明场景，管线的颜色混合已开启。

### 多解析光源采样

**L** 开关局部光，默认开启。在 Bistro 室内看桌椅和地砖上的阴影，再按 **B** 查看间接光，按 **L** 对照。切换会丢弃旧的漫反射和 TAA 历史，保留圆盘。太阳、天空和材质自发光有独立的控制，因此关闭局部光后，灯罩本身仍然发亮。

[glTF 加载器](engine/renderer/src/model/gltf_model_data.cpp) 读取活动场景中 `KHR_lights_punctual` 的点光源、聚光灯和节点变换，保留原始强度。场景沿用引擎的一盏方向光。Bistro 自带 4 盏室内点光，没有聚光灯。为配合当前画面的亮度，[Sandbox](apps/sandbox/src/main.cpp) 在导入时统一乘以 `importedLightScale = 0.00025f`，每盏点光的强度约为 5.44。这里保留了之前增强的灯具自发光，两种贡献会叠加，尚未做物理曝光标定。

- [Scene](engine/renderer/include/dd/renderer/scene.h) 用 `addLocalLight` 接收世界空间的 [LocalLight](engine/renderer/include/dd/renderer/local_light.h)，用 `clearLocalLights` 清空。每个场景最多 128 盏局部光。点光源向四周照射，聚光灯还需要指定方向和内外锥半角（弧度）。距离按平方反比衰减，`range = 0` 表示不截断。
- [LightGpuResources](engine/renderer/src/light_gpu_resources.cpp) 按帧槽保存灯表。RenderDoc 中可以检查 Surfel 反弹的 `set 2, binding 1`，以及延迟光照和透明绘制的 `set 3, binding 1`。两处指向同一份 UBO，字节 0 是有效局部灯数，字节 16 开始每盏灯占 64 字节。
- [主画面](shaders/surface_lighting.glsl) 逐灯求和。方向光用 CSM，局部光用场景 TLAS 查询从表面到灯心之间的遮挡。主画面把 MASK 三角形按实心处理，反弹追踪则检查纹理透明度。没有 Ray Query 时仍保留局部光直射，省去局部光阴影。
- [Surfel 反弹](shaders/surfel_bounce.glsl) 采用 [W298 的单灯采样思路](https://github.com/W298/SurfelGI/blob/8361942f7d799632b32d37356b8057814456a8a2/RenderPasses/Surfel/SurfelGI/SurfelRayTrace.rt.slang#L127-L157)。每个漫反射命中点从开启的太阳和局部灯中等概率抽一盏，最多发一条阴影射线。Bistro 有 5 盏候选灯，选中概率为 1/5，因此只把该灯的贡献乘 5。没有解析光时此项为零，材质自发光、天空和反弹缓存始终单独计算。

要单独检查聚光效果，可以在 `populateScene` 加完模型灯光之后插入下面这段。位置和方向取自 Bistro 吧台测试，`Scene` 会归一化方向。保留导入的点光源时可以省略第一行。

```cpp
scene.clearLocalLights();
dd_renderer::LocalLight spot;
spot.position = {-2.56f, 5.77f, 2.57f};
spot.color = {0.64f, 0.81f, 1.0f};
spot.intensity = 5.5f;
spot.range = 4.0f;
spot.direction = glm::vec3(-3.10f, 6.85f, 1.86f) - spot.position;
spot.innerConeAngle = glm::radians(16.0f);
spot.outerConeAngle = glm::radians(27.0f);
scene.addLocalLight(spot);
```

### 环境贴图照明

**E** 同时切换 HDR 天空和 Surfel 漫反射环境光，默认开启。按 **B** 单独看间接光，走到室外再按 **E** 对比背光墙面。切换后留出几帧让圆盘重新收集光照。**R/G** 只统计天空可见度，无论天空本身多亮，灰度都表示射线离开场景的比例。

默认使用 Poly Haven 的 [Overcast Soil (Pure Sky)](https://polyhaven.com/a/overcast_soil_puresky)，由 Sergej Majboroda 拍摄，Jarod Guest 编辑，采用 [CC0](https://polyhaven.com/license) 授权。2K 文件随 Sandbox 复制到 `assets/environment`。强度默认为 0.3，独立的方向光继续负责太阳直射。

- [EnvironmentMap](engine/renderer/src/environment_map.cpp) 将 2:1 经纬度 Radiance HDR 全景图上传为线性 RGBA16F，横向循环、纵向夹取。[方向映射](shaders/environment.glsl)以世界空间 +Z 为天顶，+X 对应图像中心，+Y 对应水平位置 75%。
- [SurfelRayPass](shaders/surfel_bounce.glsl) 在 `set 2, binding 0` 采样。只有真的没有命中几何体，才沿该方向读取环境辐亮度，乘以路径权重后累加。缓存未命中、达到追踪上限或轮盘赌终止不额外补光。首段启用射线引导时，环境贡献也会做采样概率补偿。
- [LightingPass](shaders/lighting.frag) 在 `set 3, binding 0` 使用同一份描述集。相机深度为 1 时用无抖动的观察方向绘制天空，模型表面通过已有间接光图接收环境光，避免重复叠加。当前环境照明覆盖漫反射，金属镜面反射和玻璃折射尚未接入。
- [Scene](engine/renderer/include/dd/renderer/scene.h) 的 `setEnvironmentMap(path)` 用于换图，空路径移除环境。用 `setEnvironmentIntensity(value)` 调节强度。换图、改变有效强度或按 E 切换会重置漫反射与 TAA 历史。强度为零、未指定环境或关闭时恢复蓝色背景。

### 在渲染管线中调用 Surfel GI

场景通过 `scene.createSurfelPool(device, physicalDevice)` 创建圆盘池。[SceneRenderer](engine/renderer/src/scene_renderer.cpp) 持有一份供局部光阴影和 GI 共用的 `SceneRayTracing`，用它和在途帧数构造 [SurfelGI](engine/renderer/include/dd/renderer/gi/surfel_gi.h)。这些对象跨帧复用。

每帧在 GeometryPass 写完 GBuffer 后调用一次。正常渲染时可以省略最后的调试输出目标。

```cpp
const auto gi = surfelGI_.record(commands, frameIndex, gbuffer.surface(), cameraBindings, lights,
                                 {image.view, colorFormat});
```

- `gbuffer.surface()` 提供尺寸、深度和法线视图。[相机和灯光绑定](engine/renderer/include/dd/renderer/frame_bindings.h)使用当前帧的描述集。灯表、环境图或环境强度变化时将 `lights.lightingChanged` 设为 `true`。
- 正常画面将 `gi.indirectDiffuse` 传给 LightingPass。它是 GI 持有的半分辨率图像视图，使用 `GENERAL` 布局，在该帧槽下次复用前有效。没有圆盘池或无法追踪漫反射时返回空句柄。
- 调试视图需要提前把输出目标转为 `COLOR_ATTACHMENT_OPTIMAL`。`gi.debugDrawn` 为 `true` 时，目标已有调试画面，跳过延迟光照、透明和 TAA，照常转换布局并提交显示。

### 观察 Surfel 圆盘、天空可见度和多次漫反射

[MSME 时间滤波学习笔记](docs/gi/MSME.md) 从一个圆盘漏采灯光的例子讲起，逐步推导均值、方差和混合权重，并说明如何在 RenderDoc 中查看这个圆盘的历史。

GeometryPass 后依次执行 [更新与回收](engine/renderer/src/gi/surfel_update_pass.cpp)、[空间网格构建](engine/renderer/src/gi/surfel_grid_build_pass.cpp)、[可选的射线查询](engine/renderer/src/gi/surfel_ray_pass.cpp)、[漫反射光照整合](engine/renderer/src/gi/surfel_integrate_pass.cpp) 和 [生成与插值](engine/renderer/src/gi/surfel_generation_pass.cpp)。下面四个调试视图跳过级联阴影、延迟光照、透明和 TAA，由 [SurfelVisualizationPass](engine/renderer/src/gi/surfel_visualization_pass.cpp) 输出画面。再按当前视图的按键即可返回正常画面，保留圆盘池和原来的 TAA 开关。

- **V · 圆盘 ID**　普通圆盘按槽位 ID 着色，休眠圆盘为亮青色。V 暂停休眠盘的倒计时和唤醒，可以转身查看已有的屏幕外样本。白点标出圆心，暗边标出半径。
- **R · 单个圆盘的天空可见度**　越多射线能离开场景，圆盘越亮。深灰表示完全遮挡，纯黑表示背景或没有画出圆盘。圆心白点只用于定位。
- **G · 模型表面的天空可见度**　在同一机位从 R 切到 G，观察多个圆盘的结果如何融合到墙面和路面上。灰度和 R 一致，深蓝表示没有可用样本，黑色表示背景。室内很少有光线能直接到达天空，建议到室外对比。
- **B · 间接漫反射**　单独查看主画面的间接光。调试时把接收光的表面当作白色漫反射面，便于观察遮阳篷、绿植等物体反射过来的颜色。深蓝表示没有可用样本。室内能被太阳照到的表面较少，暗处可能出现斑点。

在主画面或 B 视图按 **1～6** 设置普通圆盘每条路径本帧实际追踪的漫反射射线段数上限，默认 **6**。按 **1** 只看首跳，按 **6** 恢复默认上限。切换后保留普通圆盘位置，重置漫反射和 TAA 历史。对比时固定相机，每次切换后等相同的帧数。

上限为 **2～6** 时，按 **C** 切换[后续反弹缓存](shaders/surfel_bounce_cache.glsl)，按 **P** 切换[俄罗斯轮盘赌](shaders/surfel_bounce.glsl#L123-L130)（Russian Roulette，简称 RR）。两项默认开启，可独立切换。按 **1** 暂停两项，调高上限后恢复原设置。要对照完整追踪，可以按 **6**，再把窗口标题里的 `Bounce cache` 和 `RR` 都切到 `OFF`。

按 **H** 同时切换[圆盘间光照共享](shaders/surfel_integrate.comp)和[新圆盘光照继承](shaders/surfel_generate.comp)，默认开启。窗口标题显示 `Sharing ON/OFF`。切换时保留圆盘位置，重新积累间接光和 TAA 历史。关掉共享仍保留每盘独立的 MSME 时间滤波。V、R、G 视图不执行光照整合。

按 **Y** 切换[射线引导](#射线引导ray-guiding)，主画面和 **B** 共用，默认关闭。标题显示 `Guiding ON/OFF`。切换时保留圆盘位置，重新积累间接光和 TAA 历史。关闭时使用原余弦采样管线。

R、G 和 B 需要 Vulkan Ray Query。首次进入时，[加速结构](engine/renderer/src/gi/surfel_acceleration_structure.cpp) 从模型顶点和索引构建 BLAS，再用物体的世界变换构建 TLAS。移动相机可以复用它们。场景中的模型或变换变化时会同步重建。三个视图均跳过 `BLEND` 玻璃。R 和 G 将 `MASK` 树叶当作完整三角形，B 的主射线和阴影射线都按纹理透明度裁剪。

### 自适应路径分配与光照共享

主画面和 **B** 视图按 [W298 的分配规则](https://github.com/W298/SurfelGI/blob/8361942f7d799632b32d37356b8057814456a8a2/RenderPasses/Surfel/SurfelGI/SurfelUpdatePass.cs.slang#L113-L134)，用每个圆盘自己的 MSME 方差决定本帧要追踪多少条主路径。**全局上限为每帧 960 万条主路径**，只有 15 万个槽位全被普通圆盘占用且每盘都取 64 条时才达到。实际数量是所有活跃圆盘的路径数之和，后续反弹和阴影射线另计。

| 圆盘类型 | 首次追踪或重置历史 | 有历史时的范围 |
| --- | ---: | ---: |
| 普通圆盘 | 16 条 | 16～64 条 |
| 休眠圆盘 | 1 条 | 1～4 条 |

[分配着色器](shaders/surfel_ray_allocate.comp) 计算 `demand = clamp(length(variance) × 40, 0, 1)`，在上下限之间线性插值后取整数部分。例如 RGB 方差向量的长度为 0.0125 时，`demand = 0.5`，普通盘获得 40 条，休眠盘获得 2 条。[追踪着色器](shaders/surfel_ray.comp) 每组 64 个线程，每 8 个线程合作处理一个圆盘，按 ID 直接读取分配结果。

**R 和 G** 仍然固定每盘 4 条天空可见度射线，把未命中比例累积到 `Surfel.skyVisibility`，前 64 次取累计平均，此后以 1/64 的权重加入新样本。主画面与 B 用 [R2 采样序列](https://publikationen.bibliothek.kit.edu/1000179985/157854396#page=76) 选取方向，每盘按实际用掉的路径数推进序号，通常每 256 个样本换一次随机偏移。打开引导时，已有历史且本帧至少分到 16 条路径的盘每帧更换偏移。主画面与 B 之间、R 与 G 之间切换保留圆盘历史。新圆盘首次追踪、切换采样内容、改变方向光参数或从 V 返回时会重新初始化对应的历史。

圆盘共享参考 [W298 的方差驱动滤波](https://github.com/W298/SurfelGI/blob/8361942f7d799632b32d37356b8057814456a8a2/RenderPasses/Surfel/SurfelGI/SurfelIntegratePass.cs.slang#L182-L256)。[Integrate](shaders/surfel_integrate.comp) 将本盘**本帧的原始采样均值**与邻盘**上一帧经过 MSME 滤波的长期均值**加权平均。上帧可见、有历史且方差大于零的普通盘会查询网格，选择有历史、圆心互相覆盖、法线相近且贴近彼此切平面的普通邻盘，再按方向深度降低被遮挡邻盘的权重。方差越大，越偏向邻域平均。随后用 [MSME](shaders/surfel_msme.glsl) 更新每个圆盘的长期均值。MSME 参考 [W298/SurfelGI](https://github.com/W298/SurfelGI/blob/8361942f7d799632b32d37356b8057814456a8a2/RenderPasses/Surfel/SurfelGI/MultiscaleMeanEstimator.slang)（[MIT 许可](third_party/SurfelGI/LICENSE)）。

在 RenderDoc 中查看主画面或 B 视图，网格 Fill 之后依次是路径分配、追踪、整合、生成与插值。开启休眠补点时，最后还有一次写入圆盘池的调度。选中追踪，从 `set 0, binding 1` 的活跃列表取一个 `id`，在 `binding 7` 的字节偏移 `id × 4` 处读取本帧路径数。只查看活跃 ID，其他槽位可能保留旧值。

追踪的 `binding 8` 和整合的 `binding 3` 指向同一份 [SurfelRayResult](shaders/surfel.glsl)。每项占 32 字节，从 `id × 32` 开始。偏移 0 是本帧原始 RGB，偏移 12 是有效历史帧数，偏移 16 是上一帧的长期 RGB，偏移 28 为对齐填充。追踪结束时保存的旧值让各线程都能读取同一帧的邻盘光照。

打开追踪或整合的 `set 0, binding 2` 即可查看圆盘数组。每个圆盘占 80 字节，偏移 32 处保存长期光照均值，偏移 44 处保存下一条 R2 采样序号。对历史连续的圆盘，追踪前后的序号差就是本帧实际路径数。偏移 48 处的 `msmeHistory` 保存短期均值、方差及两个权重调节参数。短期和长期均值持续偏离时，滤波器会加快更新。基础权重从累计平均逐步降到 1/256，只有超出高亮阈值的部分不参与加速更新，避免丢掉偶尔命中小灯具的贡献。

### 圆盘覆盖度与新圆盘过渡

[Generate](shaders/surfel_generate.comp) 每 2×2 个屏幕像素取一个采样点，每组处理 16×16 个采样点。每点的 `coverage` 是附近普通圆盘贡献之和，可以大于 1。

- **补点**　组内最低覆盖度小于 2.0 时，选一个最低点，按 `depth × 0.3 × (2.0 − coverage)` 的概率申请新圆盘。
- **过密回收**　组内选出单个圆盘贡献最大的采样点。若该点的总覆盖度大于 4.0，按 `depth × 0.2` 的概率标记这个圆盘，下一帧由 Update 回收。

新盘从下一帧进入网格并参与覆盖度计算。屏幕插值时还会将光照权重乘以 `smoothstep(0, 240, frame)`，第 120 帧该系数为 0.5，第 240 帧达到 1。插值会按总权重归一化，因此新盘可以立即贡献光照，和老盘重叠时则逐渐增加影响。

### 新圆盘如何继承附近的间接光

主画面和 **B** 视图沿用 [W298 的初始化思路](https://github.com/W298/SurfelGI/blob/8361942f7d799632b32d37356b8057814456a8a2/RenderPasses/Surfel/SurfelGI/SurfelGenerationPass.cs.slang#L249-L269)。[Generate](shaders/surfel_generate.comp) 在确定补点位置之前，已经算出了该位置的间接光。只要插值总权重至少为 0.01，且最大方向可见度至少为 0.5，就用这个 RGB 初始化新圆盘的长期和短期均值。没有可靠邻盘时从零开始。这一步复用已有查询，不增加射线，也不改变生成概率。

下一帧，[Update](shaders/surfel_update.comp) 保留继承标记，[Integrate](shaders/surfel_integrate.comp) 将继承值和首次追踪的原始均值各取一半，交给 MSME 初始化。第二次 Update 清除继承标记。光源、反弹次数或模式变化导致追踪历史重置时，跳过旧的继承值。采样序号、方向深度和历史帧数始终从新圆盘自己的第一次追踪开始。

在 RenderDoc 中选中 Generate 的 Dispatch，从 `set 0, binding 2` 活跃列表的末尾取一个刚分配的 ID。在 `binding 4` 中检查 `frame == 0`，此时 `status == 0x06` 表示继承成功，`0x02` 表示没有继承。在 `binding 1` 的 `id × 80 + 32` 和 `id × 80 + 48` 字节处可以看到相同的初始 RGB。

### Surfel Depth 方向深度图

假设两个圆盘相距 0.3，法线相同，中间隔了一堵薄墙。供光圆盘朝接收圆盘的方向发出的射线，走了 0.08 就撞到墙。[方向深度查询](shaders/surfel_depth.glsl)发现接收点比遮挡物远，便根据命中距离的方差和采样权重，降低这份光照的贡献。圆盘之间共享、圆盘向屏幕像素插值都做这次检查。按 **H** 关闭共享后，屏幕插值仍检查遮挡。覆盖度和圆盘的生成、回收规则保持不变。

屏幕插值有一个容易忽略的情况。假设只找到一个圆盘，它的光照为 1，可见度为 0.01。直接加权平均会得到 `(1 × 0.01) / 0.01 = 1`，墙后的像素依然全亮。因此 [Generate](shaders/surfel_generate.comp) 会把插值结果再乘以候选圆盘中的最大可见度。只要有一个完全可见的候选，结果就保留原来的加权平均。这个例子里只有一个受遮挡的候选，最终结果是 0.01。

[追踪阶段](shaders/surfel_ray.comp)复用已有路径第一次命中的距离，按[半八面体映射](https://github.com/W298/SurfelGI/blob/8361942f7d799632b32d37356b8057814456a8a2/RenderPasses/Surfel/SurfelGI/SurfelIntegratePass.cs.slang#L65-L107)把法线朝向的半球分成 5×5 个方向格。每个圆盘在图集中占 **7×7 个纹素**，外围一圈复制相邻内部格子的值，避免双线性采样读到别的圆盘。图集每层约 56.1 MiB，支持反弹缓存时分配两层。方向格有限，采样稀疏或遮挡物很细时仍可能漏光。

在 RenderDoc 中选中主画面或 B 视图的追踪 Dispatch，查看 `set 0, binding 9` 的 2800 × 2625 RGBA16F 图集。双层图集选 `traceFrame % 2` 层，单层图集选第 0 层。整合在 `binding 7`、生成与插值在 `binding 10` 读取本帧这一层。每行放 400 个图块，圆盘 `id` 的图块起点是 `(id % 400, id / 400) × 7`，这里使用整数除法。可从活跃列表取一个 ID 放大查看。

| 通道 | 含义 |
| --- | --- |
| R | 首跳距离的均值，未命中或命中过远时按 A 通道的上限记录 |
| G | 距离平方的均值，用 `max(G - R × R, 0)` 估计方差 |
| B | 有效历史权重，最多 32。为 0 时该方向尚未采到样本 |
| A | 记录距离的上限，初始化时为圆盘半径的 1.25 倍。半径超出上限或缩到上限的一半以下时重新累积 |

### 射线引导（Ray Guiding）

假设地板主要收到窗边亮墙反射的光。之前采到亮墙的方向会得到更高的采样概率，其他方向仍有机会发现新光源。思路参考 [W298 的方向亮度采样](https://github.com/W298/SurfelGI/blob/8361942f7d799632b32d37356b8057814456a8a2/RenderPasses/Surfel/SurfelGI/SurfelRayTrace.rt.slang#L528-L582)。这里直接划分余弦采样的 `(u,v)` 方形，让 16 个格子在原分布下各占 1/16，方便计算权重。每盘 7×7 的方向深度图仍然负责判断遮挡。

1. [分配路径](shaders/surfel_ray_allocate.comp)后，每盘本帧至少分到 16 条主路径、16 个方向格都有历史且亮度总和大于 `1e-6`，才启用引导。[前四个线程各读一行](shaders/surfel_guiding.glsl#L17-L31)，本盘的所有路径共用这份表。其他盘按余弦分布追踪，继续收集亮度。休眠盘每帧最多 4 条，唤醒前只积累历史。
2. [选择首段方向](shaders/surfel_guiding.glsl#L33-L67)时，格子 i 的概率为 `pᵢ = 0.5 / 16 + 0.5 × Lᵢ / ΣL`，其中 Lᵢ 是该格的平均亮度。按累计概率先选行、再选列，在格内继续采样。若只有一格发光，它的概率从 6.25% 增至 53.125%。后续反弹仍用余弦采样。
3. [累加路径光照](shaders/surfel_ray.comp#L92-L127)时，每条路径乘以 `1 / (16 × pᵢ)`。越常被选中的方向，单次贡献的权重越小。从圆盘单独抽取的灯面样本有自己的概率，不乘这个系数。首跳距离的一阶、二阶矩也按修正权重累积。
4. [更新引导图](shaders/surfel_guiding.glsl#L86-L111)使用补偿前的路径亮度，未命中且没有光照的方向也计入样本。组内同步后，8 个线程各写两格，下一帧才用这些结果。复用 ID 或重新开始追踪时覆盖全部 16 格。

**RenderDoc 检查**　选中引导开启时 Ray 的第二次 Dispatch，在 `set 0, binding 14` 查看引导缓冲。圆盘 id 从字节 `id × 64` 开始，按行排列 16 对 FP16，依次为平均亮度和历史权重（最高 32）。15 万个槽位共约 9.16 MiB。设备需有 12 个可用存储缓冲绑定，绑定不足时自动使用原先支持的管线。引导只改变方向，路径预算仍由圆盘类型和方差决定。

**Bistro 实测（接入环境贴图和调整路径预算前）**　RTX 5080，2560 × 1440，Release，默认反弹上限、缓存、轮盘赌和共享。每组都从新场景开始，沿同一路线从室内走到街道，再返回室内。性能取正常画面下的整帧 GPU 耗时中位数，排除起始 64 帧，计时期间不读回数据。

| 路段 | 引导关 | 引导开 |
| --- | ---: | ---: |
| 室内静止 | 6.71 ms | 7.70 ms |
| 移动 | 9.60 ms | 11.58 ms |
| 街道 | 12.12 ms | 14.29 ms |
| 返回室内 | 8.89 ms | 10.87 ms |

另一次测试在返回室内后用 **B** 固定镜头观察 64 帧，关闭抖动和 TAA。约 74% 的主路径满足引导条件。开启后，间接光图平均亮度上升 0.21%，相邻两帧的亮度绝对差均值下降 10.12%，但各像素在 64 帧内的亮度标准差均值上升 11.50%。相邻画面变化较小，较长时间内的波动仍在。因此引导保留为可选功能。

### 漫反射路径追踪与屏幕插值

主画面的 GI 和 B 还需要 `runtimeDescriptorArray` 和 `shaderSampledImageArrayNonUniformIndexing`。[漫反射路径追踪](shaders/surfel_bounce.glsl) 对实际发射的射线寻找最近的有效三角形，用重心坐标插值 UV 和法线，读取基础色、金属度和自发光。命中点朝向抽到的灯时，用阴影射线检查直射光。即使该点在阴影里，路径仍可继续到下一处表面，命中点无需预先生成圆盘。

以圆盘 → 墙 A → 墙 B 为例，墙 B 朝圆盘传回的光要乘上墙 A 的漫反射率。着色器用 `throughput` 逐跳累乘基础色和非金属比例。每个表面的自发光先计入，抽到的解析光经过该表面反射后再计入。射线离开场景时保留已收集的光，累加路径权重乘以该方向的环境辐亮度。每段路径最多查询一次最近交点、一次解析光遮挡和一次自发光灯面遮挡。

插值参考 [SurfelPlus 的生成与评估流程](https://github.com/WANG-Ruipeng/SurfelPlus/blob/master/shaders/surfel_generation_pass.comp#L101-L147)。[Generate](shaders/surfel_generate.comp) 遍历当前格子，按距离、法线、圆盘年龄和离切平面的高度对样本加权平均。在 RenderDoc 中选中 Generate 的 Dispatch，查看 set 0 的 binding 9。G 输出半分辨率 R32F 可见度，启用 GI 的主画面和 B 输出半分辨率 RGBA16F 线性 RGB（辐照度除以 π），红通道为 `-1` 表示无样本。其他模式输出覆盖度。[上采样](shaders/surfel_upsample.glsl) 根据深度和几何法线放大结果，减少物体边缘的串色。只有 [B 视图](shaders/surfel_gather.frag) 用 `1 - exp(-4 * RGB)` 提亮并压缩动态范围。

### 为什么要主动采样灯具

Bistro 的灯具很亮，发光区域却很小。只朝半球发射射线时，相邻两个圆盘可能一个正好打中灯泡，另一个连续多帧都没打中，插值后地面上就出现成片的亮斑和暗斑。

1. [Model](engine/renderer/src/model/model.cpp) 在模型加载时读取自发光贴图，在每个发光三角形内取 7 个点估算线性亮度。小片亮区可能被漏掉，因此保留少量抽样概率。
2. [加速结构](engine/renderer/src/gi/surfel_acceleration_structure.cpp) 按实例变换得到世界空间三角形，以面积乘估算亮度作为权重，双面灯具权重翻倍。将分布预先整理成别名表，GPU 每次只需随机选一个槽，再决定使用该槽还是备选槽。[RayPass](engine/renderer/src/gi/surfel_ray_pass.cpp) 通过推送常量传入灯面数量和设备地址。
3. [灯面采样](shaders/surfel_emitter.glsl) 在选中的三角形上均匀取一点，按实际 UV 读取发光颜色和透明度，检查朝向和遮挡。场景没有灯面时跳过这一步。
4. 半球射线也可能打到同一盏灯。多重重要性采样（MIS）先把灯面的面积概率密度换成方向概率密度，再按 `p² / (p² + q²)` 分摊贡献。首跳开启射线引导时使用实际的混合方向概率。命中反弹缓存后无需再为下一跳抽灯。

### 用附近圆盘的缓存完成后续反弹

[默认设置](engine/renderer/include/dd/renderer/scene_renderer.h)采用 [W298 普通圆盘的参数](https://github.com/W298/SurfelGI/blob/8361942f7d799632b32d37356b8057814456a8a2/RenderPasses/Surfel/SurfelGI/SurfelGI.h#L51-L56)。标题中的 `GI steps 3 / max 6` 表示普通圆盘从第 3 跳起每次命中都尝试查缓存，每条路径本帧最多发出 6 段漫反射射线。休眠圆盘的两个数值都翻倍。缓存里可能含有更早帧的反弹光。阴影射线单独计算。

[路径追踪](shaders/surfel_bounce.glsl#L133-L207)先收集当前表面的自发光和直接光，准备下一次反射。射线离开场景、命中单面材质背面、没有漫反射能量或采样方向无效时，路径提前结束。缓存查询时机参考 [W298 的 handleHit](https://github.com/W298/SurfelGI/blob/8361942f7d799632b32d37356b8057814456a8a2/RenderPasses/Surfel/SurfelGI/SurfelRayTrace.rt.slang#L407-L438) 和 [finalize](https://github.com/W298/SurfelGI/blob/8361942f7d799632b32d37356b8057814456a8a2/RenderPasses/Surfel/SurfelGI/SurfelRayTrace.rt.slang#L313-L368)。默认同时开启轮盘赌和缓存。下表以普通圆盘为例。

| 已完成的跳数 | 何时查缓存 | 查不到时 |
| --- | --- | --- |
| 第 1、2 跳 | 轮盘赌失败时查。通过时保持权重，直接追踪下一跳 | 保持权重，继续追踪 |
| 第 3～5 跳 | 直接查 | 继续追踪 |
| 第 6 跳 | 最后查一次 | 结束，不发第 7 段射线 |

[查缓存](shaders/surfel_bounce_cache.glsl)时，先看命中点所在格子的引用数。引用数不超过 64 时遍历全格。超过 64 时直接按未命中处理，也不在该格申请休眠盘。这个阈值只影响反弹缓存查询，建表时仍会记录这些引用。排除发射射线的圆盘自身，要求候选圆盘覆盖命中点，有至少 4 帧历史，并通过法线、切平面距离和方向深度检查。有效权重足够时，取邻盘上一帧的 `indirectDiffuse` 加权平均，乘以路径权重 `throughput`，加到已收集的光照上并结束路径。有效的黑色样本也能结束路径。

Ray 只读邻盘的长期均值，等所有圆盘追踪完成，[Integrate](shaders/surfel_integrate.comp) 才通过 MSME 更新这个字段。方向深度图集保留两层供交替读写。切换光照、场景、反弹上限、缓存或轮盘赌后，追踪会重新累积历史。

### 休眠圆盘（Sleeping Surfel）

相机看着地板，地板上的圆盘把射线发向身后的墙。墙面从未出现在 GBuffer 里，屏幕补点无法覆盖它。这条射线可以为墙面申请一个休眠圆盘。新盘从下一帧开始自己采样，积累的光照供后来的射线查询。当前这条路径仍按缓存未命中的规则继续追踪。

1. [登记请求](shaders/surfel_bounce_cache.glsl#L19-L52)。追踪历史满 4 帧后，如果缓存未命中、格子有效、格内已有引用少于 8 个，且命中点没有同面圆盘覆盖，就尝试登记位置和法线。每格每帧最多接受 [8 个请求](shaders/surfel_grid_config.h#L13)。这两项检查独立生效，例如已有 7 个引用的格子仍能接受 8 个新请求。
2. [分配 ID](shaders/surfel_generate_sleeping.comp)。屏幕补点优先，[下一次调度](engine/renderer/src/gi/surfel_generation_pass.cpp#L177-L189)处理有效请求，从同一个 [dead 空闲栈](shaders/surfel_spawn.glsl)取 ID。全场景没有固定的每帧新增配额。普通盘和休眠盘共用 15 万个槽位，合计占用达到 12 万时暂停新增休眠盘，剩余空间留给普通盘。
3. [追踪与积累](shaders/surfel_ray_allocate.comp)。目标半径为普通盘的 4 倍，上限仍为半格。首次追踪用 1 条主路径，之后按 MSME 方差分配 1～4 条。默认第 1～5 跳使用轮盘赌，第 6 跳起直接查缓存，最多追踪 12 段。休眠盘独立更新 MSME 和方向深度，不参与屏幕覆盖、插值、光照继承或邻盘空间平均。
4. [唤醒与回收](shaders/surfel_update.comp#L28-L92)。休眠寿命为 60 帧。上一帧在缓存查询中提供正权重的次数超过 32 时续满寿命，这个计数包含总权重不足的查询。寿命耗尽时回收。达到 80% 时保留已有的有效休眠盘，避免刚生成的圆盘在积累足够历史前就被批量清退。[屏幕采样看到同一表面](shaders/surfel_generate.comp#L67-L76)后，下一次 Update 保留原 ID 和光照，恢复普通半径和 1200 帧寿命。

主画面和 **B** 默认开启休眠补点。按 **V** 暂停追踪，转身查看亮青色的休眠盘。退出 V 时恢复更新，重新积累追踪历史。按 **C** 关闭缓存、改为单跳或进入 R/G 时释放仍在休眠的盘。场景模型或变换导致加速结构重建时，丢弃旧的休眠命中点。只有 10 个可用存储缓冲绑定时保留普通缓存，达到 11 个时启用休眠补点。

在 RenderDoc 中选中 Ray 的 Dispatch，打开 `set 0, binding 13`。前 655,360 个 `uint` 是各格的申请次数，可能大于 8。字节偏移 2,621,440 处的 `requestCount` 给出有效请求总数。请求数组从字节偏移 2,621,456 开始，每项 32 字节，项内偏移 0 为位置、12 为格子索引、16 为法线。只查看前 `requestCount` 项，按格子索引统计每格最多有 8 项。最后一次补点调度从 `binding 5` 读取同一缓冲，实际新建数还取决于池中可用的空间。

通过 `binding 4` 读取 `recycleInfo[id]`，每项 20 字节，依次为寿命、年龄、状态、最后可见帧和引用数。`0x01` 表示休眠，`0x03` 表示休眠且已被看到，准备唤醒。

上述做法参考 W298 的[射线命中点补点](https://github.com/W298/SurfelGI/blob/8361942f7d799632b32d37356b8057814456a8a2/RenderPasses/Surfel/SurfelGI/SurfelRayTrace.rt.slang#L313-L351)和[休眠盘更新](https://github.com/W298/SurfelGI/blob/8361942f7d799632b32d37356b8057814456a8a2/RenderPasses/Surfel/SurfelGI/SurfelUpdatePass.cs.slang#L44-L121)。DD_Engine 将命中登记与写池拆成两次调度，避免追踪过程中修改活跃名单。

以下数据测于接入射线引导前。在 RTX 5080 上以 2560 × 1440 跑 Bistro，开启轮盘赌和反弹缓存。与原先全局每帧最多 64 个休眠盘的版本相比，改为每格每帧最多 8 个并跳过密集格后，室内第 128、180、244 帧的普通盘主路径中，由缓存结束的比例从 53.25% 升到 55.10%。移动段抽样从 32.43% 降到 30.98%。休眠盘也需要建表和采样，路径预算随活跃盘数增长。这次测试各段整帧 GPU 耗时中位数如下，已排除前 64 帧和读回帧。

| 路段 | 帧数 | 原先全局限 64 | 当前每格限 8 |
| --- | ---: | ---: | ---: |
| 室内静止 | 177 | 5.51 ms | 6.85 ms |
| 移动 | 239 | 8.60 ms | 9.69 ms |
| 街道 | 39 | 11.05 ms | 11.97 ms |
| 返回室内 | 39 | 8.86 ms | 9.08 ms |

### 轮盘赌与亮度

[轮盘赌](shaders/surfel_bounce.glsl#L123-L130) 用当前路径权重的线性亮度计算通过概率 `p = min(1, dot(throughput, vec3(0.2126, 0.7152, 0.0722)))`。假设一次反射后的 RGB 权重均为 0.25，通过概率就是 25%。

- **开缓存**时，通过就继续追踪，失败就查缓存，查不到仍继续追踪。两条分支都可能带回光照，因此都保留 0.25。若再给通过的路径除以 `p`，相同后续光照的平均贡献就会被放大到 `2 - p` 倍。
- **关缓存**时，失败会结束路径。通过的 25% 需要把后续权重除以 0.25，变成 1，才能保持原来的期望贡献。已累加的光照不参与这次补偿。

| 缓存 C | 轮盘赌 P | 默认 3 / 6 跳时的行为 |
| --- | --- | --- |
| 开 | 开 | 前两跳通过时继续追踪，失败时查缓存。两条分支保持原权重 |
| 开 | 关 | 前两跳跳过轮盘赌和缓存，第 3 跳起直接查缓存 |
| 关 | 开 | 前两跳失败时结束，通过时给后续贡献乘以 `1 / p` |
| 关 | 关 | 实际追踪到路径自然结束或达到上限 |

以下为旧版数据，测于接入休眠圆盘、修正缓存权重和加入灯面采样之前。在 RTX 5080 上以 2560 × 1440 固定观察 Bistro 室内，依次测量两项全开、只开缓存、两项全关，再倒序重复。每组 235 帧，排除前 64 帧和最后的读回帧，每种配置统计 340 帧 GPU 耗时的中位数。亮度取每组末帧半分辨率间接光图有效像素的平均线性亮度，再对两组取平均。

| 配置 | 路径分配、追踪和整合合计 | 整帧 GPU 耗时 | 间接光亮度 |
| --- | ---: | ---: | ---: |
| 缓存和轮盘赌全开 | 1.230 ms | 4.520 ms | 0.11355 |
| 只开缓存 | 1.217 ms | 4.442 ms | 0.09960 |
| 两项全关 | 0.377 ms | 4.060 ms | 0.09963 |

旧版在这个机位保持缓存开启时，打开轮盘赌后间接光亮度提高约 14%。尽管实际追踪的射线段减少，提前查询邻盘也有开销。结果只代表这个机位和测试配置。

### 在 RenderDoc 检查反弹

选中 Ray 的追踪 Dispatch，查看 Push Constants 中的 `rayStep`、`maxStep`、`cacheEnabled` 和 `rouletteEnabled`。在支持反弹缓存的设备上，`set 0` 的 `binding 2` 在偏移 `id × 80 + 32` 处存有上一帧的间接光 RGB。`binding 9` 的 `1 - traceFrame % 2` 层提供历史方向深度，`traceFrame % 2` 层写入本帧深度。`binding 10/11` 分别提供格子信息和圆盘 ID 表。

[`binding 12`](shaders/surfel_ray.comp#L61-L70) 每个活跃圆盘占 16 字节。从 `id × 16` 处读取本帧四个 `uint`。缓存开启时，用失败次数减去回退次数即可得到轮盘赌失败后提前命中缓存的次数。

| 字节偏移 | 字段 | 含义 |
| --- | --- | --- |
| +0 | `cacheHits` | 通过缓存结束的路径数，包含最后一跳命中 |
| +4 | `rouletteFailures` | 轮盘赌失败次数，默认普通盘每条路径最多两次，休眠盘最多五次 |
| +8 | `rouletteFallbacks` | 轮盘赌失败且未命中缓存，继续实际追踪的次数 |
| +12 | `tracedSegments` | 实际发出的漫反射射线段数，计入未命中，排除阴影射线 |

### GBuffer 附件

| 附件 | 存储内容 |
| --- | --- |
| Color 0 | RGB 基础色，A 金属度 |
| Color 1 | RG 为应用法线贴图后的世界空间法线，BA 为几何法线，两者都使用八面体编码 |
| Color 2 | R 粗糙度，G 环境遮蔽（AO） |
| Color 3 | RGB 自发光 |
| Color 4 | RG 为从上一帧到本帧的屏幕 UV 位移，B、A 分别为上一帧和本帧的视空间深度 |
| Depth | 相机深度，供延迟光照重建世界坐标，供透明绘制进行深度测试 |

运动向量由同一顶点在本帧与上一帧的裁剪空间位置计算，包含相机和物体的变换。可以对照几何着色器的输出与 TAA 中的历史采样阅读。[顶点变换](shaders/geometry.vert) · [GBuffer 写入](shaders/geometry.frag) · [TAA 混合](shaders/taa.frag)

## 在 Windows 上构建和运行

使用 Visual Studio 2026 的 x64 C++ 工具链、CMake 4.2 或更新版本，以及包含 `glslc` 的 Vulkan SDK。显卡和驱动需支持 Vulkan 1.3 的动态渲染和 Synchronization 2。Debug 构建启用 `VK_LAYER_KHRONOS_validation`。CMake 优先使用已安装的 GLM 1.0.3 或兼容版本，首次配置时也可以自动下载固定版本。

在仓库根目录打开 PowerShell。下面的命令使用 Visual Studio 自带的 CMake 构建并启动 [Living Room](assets/models/living_room/CREDITS.md)。

```powershell
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vsInstall = & $vswhere -latest -version '[18.0,19.0)' -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$vsCmake = Join-Path $vsInstall 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'

& $vsCmake --preset vs2026
& $vsCmake --build --preset debug
.\out\build\vs2026\apps\sandbox\Debug\dd_sandbox.exe
```

在客厅里按 **B** 单独查看间接光，观察靠窗扶手椅、茶几下方和墙角。再按一次回到主画面。当前版本使用方向光、HDR 天空与模型自带的自发光材质，没有局部灯光。

要观察红绿墙反射到白色箱子上的颜色，可以直接运行 [Cornell Box](assets/models/cornell_box/CREDITS.md)。

```powershell
.\out\build\vs2026\apps\sandbox\Debug\dd_sandbox.exe .\assets\models\cornell_box\cornell_box.gltf
```

可在模型路径之后传入自定义环境图，例如 `dd_sandbox.exe my_scene.gltf my_sky.hdr`。贴图路径支持相对当前工作目录的路径，省略时使用随程序部署的 HDR。

默认窗口绘制区域为 **2560 × 1440**，渲染分辨率随窗口尺寸变化。**W/S** 沿视线前进或后退，**A/D** 左右平移，**按住鼠标右键拖动**转动视角，**T** 切换默认开启的 TAA，**E** 切换环境贴图照明，**L** 切换点光和聚光，**V** 查看圆盘 ID，**R** 查看单个圆盘的天空可见度，**G** 查看插值后的表面可见度，**B** 查看间接漫反射，**H** 切换圆盘光照共享，**Y** 切换射线引导，**C** 切换后续反弹缓存，**P** 切换俄罗斯轮盘赌，**1～6** 设置反弹上限。窗口标题显示帧率、当前模式和适用时的反弹上限。

### 运行 Bistro 室内外场景

Bistro 的模型和纹理由使用者在本地生成。下载 `Bistro_v5_2.zip`，准备 Blender 4.4 以及安装了 Pillow 和 NumPy 的 Python，然后在仓库根目录执行下面的命令，将示例路径换成本机路径。[NVIDIA ORCA 场景下载](https://developer.nvidia.com/orca/amazon-lumberyard-bistro) · [资源转换脚本](tools/prepare_bistro.py)

```powershell
python tools/prepare_bistro.py "D:/downloads/Bistro_v5_2.zip" --blender "D:/Blender/blender.exe"
& $vsCmake --build --preset debug
.\out\build\vs2026\apps\sandbox\Debug\dd_sandbox.exe .\assets\models\bistro\combined\Bistro.gltf
```

转换器将室外几何缩放到室内场景的 0.625 倍，清理重叠门面和闭合门扇，保留室内相机，使两个区域连通。它将 DDS 纹理转成 PNG，并为两种窗玻璃配置 Alpha 混合。默认纹理最长边为 1024 像素，可通过 `--max-texture-size` 调整。生成目录为 `assets/models/bistro/combined/`，包含场景文件、原始许可证和转换说明。

转换器将餐厅的灯笼、吊灯、吊扇灯和壁灯自发光强度设为 **64 倍**，保留室外灯具和招牌的原始强度。[glTF 加载器](engine/renderer/src/model/gltf_model_data.cpp) 在读取材质时将 [KHR_materials_emissive_strength](https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_materials_emissive_strength) 的系数乘入自发光 RGB，灯具本身和 Surfel 反弹光共用这个值。

已有 Bistro 资源可以直接改灯光，无需重新转换 FBX。下面的命令会更新指定的 glTF 文件。将 `64` 改为 `1` 可以恢复原始强度，改为 `0` 可以关闭这四种灯具的自发光。重新构建后启动 Sandbox，按 **B** 观察间接光。

```powershell
python tools/prepare_bistro.py --update-lamps assets/models/bistro/combined/Bistro.gltf --lamp-strength 64
& $vsCmake --build --preset debug
```

构建会将场景资源复制到可执行文件旁。无参数启动时，Sandbox 按[启动场景列表](assets/startup-scenes.txt)从上到下加载第一个存在的模型。要把 Bistro 设为默认场景，将合并场景移到第一行并重新构建。也可在 Visual Studio 的调试参数中传入模型的绝对路径。

## 模型、材质与代码入口

- **场景和相机**　从 `populateScene` 开始。加载器生成 CPU 端的 `ModelData`，`Model` 持有 GPU 网格和材质，`SceneObject` 保存模型引用和世界变换。场景持有活动相机、方向光和局部灯表。可用模型自带的相机位姿，也可按模型范围自动取景。[Sandbox 入口](apps/sandbox/src/main.cpp) · [Scene](engine/renderer/include/dd/renderer/scene.h)
- **模型与网格上传**　支持静态 glTF/GLB 三角网格，以及使用单张漫反射贴图的 OBJ。顶点和索引在加载时通过暂存缓冲复制到设备本地缓冲，绘制时按部件绑定对应材质。[glTF 加载](engine/renderer/src/model/gltf_model_data.cpp) · [MeshBuffers](engine/vulkan/src/mesh_buffers.cpp)
- **材质与纹理**　材质描述集 `set 0` 的 binding 0、1、2 分别绑定基础色、法线和 ORM 纹理，binding 3 绑定材质参数，binding 4 绑定自发光纹理。支持 UV0、外部贴图和 GLB 内嵌图像。纹理上传时生成 mipmap，采样器根据设备能力启用最高 16× 各向异性过滤。[ModelTexture](engine/renderer/src/model/model_texture.cpp)
- **模块划分**　`engine/platform/` 管理 Win32 窗口与输入，`engine/vulkan/` 管理设备、交换链和 GPU 资源，`engine/renderer/` 组织场景与各个 Pass。GLSL 源码在 `shaders/`，构建时编译为 SPIR-V。早期前向渲染代码保存在 [reference/forward](reference/forward)，可与当前延迟路径对照阅读。
