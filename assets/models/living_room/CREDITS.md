# Living Room

原作出自 [Jay-Artist](https://www.blendswap.com/user/Jay-Artist)。NVIDIA 使用 [Morgan McGuire 的图形学资源库](https://casual-effects.com/data/)中的版本改编。模型与贴图使用 [CC BY 3.0](https://creativecommons.org/licenses/by/3.0/) 授权。详见 [NVIDIA 署名说明](https://github.com/NVIDIAGameWorks/Path-Tracing-SDK-Media/blob/4fd69dcd107f6638ad657a36039602d55573b87e/ArtLicenses.txt#L4)。

DD_Engine 从 [RTXGI-Assets](https://github.com/NVIDIA-RTX/RTXGI-Assets/tree/6c3caa658d419a00866fcf6b387b0140c1950e17/LivingRoom) 获取客厅模型、几何缓冲和 glTF 引用的 16 张 JPEG 贴图。保留原始网格、材质和贴图。

本地 glTF 加入了 [NVIDIA 示例配置](https://github.com/NVIDIA-RTX/RTXGI-Assets/blob/6c3caa658d419a00866fcf6b387b0140c1950e17/LivingRoom.scene.json)中的相机位置，相机向下倾斜 7°。房间和相机通过同一个父节点绕 Y 轴转动 180°，让 Sandbox 的方向光从窗外照入。使用引擎的投影和 HDR 天空。未加载示例配置中单独引用的 BrainStem 机器人。
