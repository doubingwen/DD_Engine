# DD_Engine

DD_Engine 是一个用 C++20 和 Vulkan 1.3 编写的实时渲染引擎。Windows 上的 `dd_sandbox` 用来浏览场景和验证渲染效果。当前的 Bistro 场景用延迟 PBR 绘制建筑和街道，用前向 Alpha 混合绘制窗玻璃，最后通过运动向量和历史帧做时域抗锯齿（TAA）。

## 一帧是怎样画出来的

从 [SceneRenderer::recordCommands](engine/renderer/src/scene_renderer.cpp) 可以看到完整的命令录制顺序。引擎使用 Vulkan 动态渲染、Synchronization 2 和两套帧资源。

| 顺序 | 渲染阶段 | 主要输入与输出 |
| --- | --- | --- |
| 1 | [ShadowPass](engine/renderer/src/passes/shadow_pass.cpp) | 从方向光视角绘制四级 CSM，每级写入深度图数组的一层，分辨率为 2048 × 2048。阴影覆盖相机前方 24 个场景单位，采样时使用 PCF 和级联边缘混合。 |
| 2 | [GeometryPass](engine/renderer/src/passes/geometry_pass.cpp) | 绘制不透明和 Alpha 裁剪部件，写入五个 GBuffer 颜色附件及相机深度。树叶等裁剪材质在几何和阴影阶段使用相同的透明度阈值。 |
| 3 | [LightingPass](engine/renderer/src/passes/lighting_pass.cpp) | 绘制全屏三角形，从深度重建世界坐标，结合 GBuffer 和 CSM 计算方向光的 GGX 直接光照，再叠加受 AO 调节的常量环境光与材质自发光。 |
| 4 | [TransparentPass](engine/renderer/src/passes/transparent_pass.cpp) | 将 glTF 的 `BLEND` 部件按中心的视空间深度从远到近排序。玻璃复用方向光和 CSM，用只读场景深度做遮挡测试，将颜色混合到已有光照结果上。 |
| 5 | [TAAPass](engine/renderer/src/passes/taa_pass.cpp) | 输入本帧 HDR 颜色、运动向量和上一帧历史图。通过重投影、深度检查与邻域颜色限制完成混合，同时写出显示颜色和下一帧历史图。关闭 TAA 时，光照和透明阶段直接写入交换链图像。 |

用 RenderDoc 检查透明混合时，可以在延迟光照的全屏 Draw 和 TAA 的全屏 Draw 之间找玻璃的 `vkCmdDrawIndexed`。选中该事件，颜色附件中已经有不透明场景，管线的颜色混合已开启。

### 观察 Surfel 圆盘

按 **V** 切换正常画面和圆盘视图。两种模式都在 GeometryPass 后执行 [更新与回收](engine/renderer/src/gi/surfel_update_pass.cpp)、[空间网格构建](engine/renderer/src/gi/surfel_grid_build_pass.cpp) 和 [生成](engine/renderer/src/gi/surfel_generation_pass.cpp)。圆盘视图跳过阴影、光照、透明和 TAA，由 [SurfelVisualizationPass](engine/renderer/src/gi/surfel_visualization_pass.cpp) 直接显示池中的存活圆盘。切回时保留圆盘池和原来的 TAA 开关。

每个圆盘的颜色由槽位 ID 决定，白点标出圆心，暗边标出半径。黑色表示该像素没有画出圆盘，可能是背景、圆盘之间的空隙或深度不匹配。这个视图展示圆盘几何，颜色不代表覆盖度或间接光强度。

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

在仓库根目录打开 PowerShell。下面的命令使用 Visual Studio 自带的 CMake，并运行仓库附带的 Viking Room，适合首次验证安装。[Viking Room 资源说明](assets/models/viking_room/CREDITS.md)

```powershell
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vsInstall = & $vswhere -latest -version '[18.0,19.0)' -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$vsCmake = Join-Path $vsInstall 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'

& $vsCmake --preset vs2026
& $vsCmake --build --preset debug
.\out\build\vs2026\apps\sandbox\Debug\dd_sandbox.exe .\assets\models\viking_room\viking_room.obj
```

默认窗口绘制区域为 **2560 × 1440**，渲染分辨率随窗口尺寸变化。**W/S** 沿视线前进或后退，**A/D** 左右平移，**按住鼠标右键拖动**转动视角，**T** 切换默认开启的 TAA，**V** 切换 Surfel 圆盘视图。窗口标题显示帧率和当前模式。

### 运行 Bistro 室内外场景

Bistro 的模型和纹理由使用者在本地生成。下载 `Bistro_v5_2.zip`，准备 Blender 4.4 以及安装了 Pillow 和 NumPy 的 Python，然后在仓库根目录执行下面的命令，将示例路径换成本机路径。[NVIDIA ORCA 场景下载](https://developer.nvidia.com/orca/amazon-lumberyard-bistro) · [资源转换脚本](tools/prepare_bistro.py)

```powershell
python tools/prepare_bistro.py "D:/downloads/Bistro_v5_2.zip" --blender "D:/Blender/blender.exe"
& $vsCmake --build --preset debug
.\out\build\vs2026\apps\sandbox\Debug\dd_sandbox.exe
```

转换器将室外几何缩放到室内场景的 0.625 倍，清理重叠门面和闭合门扇，保留室内相机，使两个区域连通。它将 DDS 纹理转成 PNG，并为两种窗玻璃配置 Alpha 混合。默认纹理最长边为 1024 像素，可通过 `--max-texture-size` 调整。生成目录为 `assets/models/bistro/combined/`，包含场景文件、原始许可证和转换说明。

构建会将 Bistro 资源复制到可执行文件旁。无参数启动时，Sandbox 按配置优先加载合并场景，其次尝试室内场景。也可在 Visual Studio 的调试参数中传入其他模型路径。[启动场景列表](assets/startup-scenes.txt)

## 模型、材质与代码入口

- **场景和相机**　从 `populateScene` 开始。加载器生成 CPU 端的 `ModelData`，`Model` 持有 GPU 网格和材质，`SceneObject` 保存模型引用和世界变换。场景持有活动相机和方向光。可用模型自带的相机位姿，也可按模型范围自动取景。[Sandbox 入口](apps/sandbox/src/main.cpp) · [Scene](engine/renderer/include/dd/renderer/scene.h)
- **模型与网格上传**　支持静态 glTF/GLB 三角网格，以及使用单张漫反射贴图的 OBJ。顶点和索引在加载时通过暂存缓冲复制到设备本地缓冲，绘制时按部件绑定对应材质。[glTF 加载](engine/renderer/src/model/gltf_model_data.cpp) · [MeshBuffers](engine/vulkan/src/mesh_buffers.cpp)
- **材质与纹理**　材质描述集 `set 0` 的 binding 0、1、2 分别绑定基础色、法线和 ORM 纹理，binding 3 绑定材质参数，binding 4 绑定自发光纹理。支持 UV0、外部贴图和 GLB 内嵌图像。纹理上传时生成 mipmap，采样器根据设备能力启用最高 16× 各向异性过滤。[ModelTexture](engine/renderer/src/model/model_texture.cpp)
- **模块划分**　`engine/platform/` 管理 Win32 窗口与输入，`engine/vulkan/` 管理设备、交换链和 GPU 资源，`engine/renderer/` 组织场景与各个 Pass。GLSL 源码在 `shaders/`，构建时编译为 SPIR-V。早期前向渲染代码保存在 [reference/forward](reference/forward)，可与当前延迟路径对照阅读。
