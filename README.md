# DD_Engine

DD_Engine 是一个基于 **C++20 和 Vulkan 1.3** 的实时渲染引擎，可以在 Windows 上加载三维场景，实时预览材质、光照和阴影。

项目目前的重点是 **Surfel 全局光照（GI）**。引擎用光线追踪模拟光在物体表面之间的多次反弹。在 Cornell Box 场景中，红墙和绿墙反射的光会给白色箱子染上淡淡的红色和绿色。

## 已实现的功能

- **场景与材质**　可加载静态 glTF、GLB 和基础 OBJ 模型，支持多材质、法线贴图和自发光。
- **渲染管线**　不透明物体使用延迟渲染，玻璃等透明物体使用前向渲染，支持时域抗锯齿（TAA）。
- **光照与阴影**　实现了基于物理的着色（PBR）、方向光、点光源、聚光灯、级联阴影和 HDR 环境照明。
- **全局光照**　用分布在物体表面的小圆盘（Surfel）缓存和共享间接光，结合自适应采样和时间滤波降低噪声。

## 运行示例

安装 Visual Studio 2026 的 C++ 工具链、CMake 4.2+ 和 Vulkan SDK 后，在仓库根目录用 PowerShell 运行以下命令。

```powershell
cmake --preset vs2026
cmake --build --preset release
.\out\build\vs2026\apps\sandbox\Release\dd_sandbox.exe
```

默认进入 [Living Room](assets/models/living_room/CREDITS.md)。用 **WASD** 移动，按住鼠标右键拖动视角。按 **V** 查看圆盘分布，按 **B** 单独查看间接光，再按一次回到正常画面。

也可以把模型路径作为启动参数，切换到仓库自带的 [Cornell Box](assets/models/cornell_box/CREDITS.md)。[Bistro](tools/prepare_bistro.py) 室内外场景需单独准备资源。

基础渲染需要支持 Vulkan 1.3 的显卡和驱动。Surfel GI 还需要 Ray Query 和材质纹理索引支持。

## 相关资料

[渲染管线源码](engine/renderer/src/scene_renderer.cpp) · [Surfel GI 源码](engine/renderer/src/gi) · [MSME 滤波笔记](docs/gi/MSME.md) · [实现与调试详解（存档）](https://github.com/doubingwen/DD_Engine/blob/ff0e10867fa1e02f58fd72c991cbd19ad469599b/README.md)

全局光照实现参考了 [SurfelPlus](https://wangruipeng.com/SurfelPlus/) 和 [W298/SurfelGI](https://github.com/W298/SurfelGI)（[MIT 许可](third_party/SurfelGI/LICENSE)）。默认环境贴图来自 [Poly Haven](https://polyhaven.com/a/overcast_soil_puresky)。
