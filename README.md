# DD_Engine

一个用 C++20 和 Vulkan 构建的渲染引擎。Sandbox 是引擎功能的运行入口，每完成一项功能，就能在这里独立验证它。

## 构建与运行

Windows 的 `vs2026` 预设使用 Visual Studio 2026 的 C++ 工具链、带 `glslc` 的 Vulkan SDK 1.3 或更新版本，以及 CMake 4.2 或更新版本。如果 `PATH` 里的 CMake 版本更旧，可以在仓库根目录用 PowerShell 调用 Visual Studio 自带的 CMake。

```powershell
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vsInstall = & $vswhere -latest -version '[18.0,19.0)' -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$vsCmake = Join-Path $vsInstall 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'

& $vsCmake --preset vs2026
& $vsCmake --build --preset debug
.\out\build\vs2026\apps\sandbox\Debug\dd_sandbox.exe
```

Windows Sandbox 使用透视相机显示 Viking Room。按住鼠标右键拖动可左右转头、上下看，松开右键停止转向。W/S 沿当前视线前进、后退，A/D 相对当前视角左右平移，可以组合按键斜向移动。窗口失焦时结束拖动并清除按键状态。启动时输出设备、模型顶点数和三角形数。构建会把模型资源复制到可执行文件旁边的 `assets/models/viking_room/`，可以直接从 Visual Studio 启动。窗口缩放时更新交换链和深度附件，最小化时等待窗口消息。Debug 构建使用 `VK_LAYER_KHRONOS_validation`。

模型读取器使用 tinyobjloader 读取 OBJ 的位置、UV 和索引，从 MTL 的 `map_Kd` 找到颜色贴图。本示例支持使用同一张 PNG 颜色贴图的网格。stb_image 解码 PNG 后，程序通过暂存缓冲上传像素，片元着色器通过 `set = 0, binding = 0` 读取图像并进行线性采样。资源来源和许可见 [Viking Room 署名](assets/models/viking_room/CREDITS.md)。

## 目录与职责

| 目录 | 职责 |
| --- | --- |
| `apps/sandbox/` | 组装引擎模块，运行开发中需要验证的功能。 |
| `assets/models/` | 每个模型一个目录，OBJ、MTL 和贴图保留相对路径。 |
| `engine/platform/` | 创建 Win32 窗口并处理窗口消息。 |
| `engine/vulkan/` | 封装 Vulkan 实例、设备、交换链和图形管线。 |
| `engine/renderer/` | 组织每帧的图像获取、命令录制、提交和显示。 |
| `shaders/` | 存放 GLSL 源码。构建时用 `glslc` 编译成 SPIR-V 并嵌入渲染模块。 |

CMake 中的渲染依赖方向为 `dd_sandbox` → `dd::renderer` → `dd::vulkan` → `Vulkan::Vulkan`。Vulkan 后端和渲染模块的 C++ 命名空间分别是 `dd_vulkan` 和 `dd_renderer`。引擎模块各自提供 CMake target，跨模块依赖通过 `target_link_libraries` 声明。声明放在 `.h`，实现放在 `.cpp`。调用方可用的头文件放在 `include/dd/<模块名>/`，模块的实现和内部头文件放在 `src/`。

Sandbox 负责组装窗口和渲染所需的模块。Vulkan 模块独立于 Sandbox 和窗口库，平台接入时由调用方提供实例所需的扩展及创建 Surface 所需的窗口信息。
