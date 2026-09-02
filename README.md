# OpenGL Learn — 渐进式 OpenGL 4.6 学习工程

一套从零开始、分阶段、逐层次的 OpenGL 学习代码，目标是从图形管线基础一路推进到
高级渲染（PBR / IBL / 延迟渲染 / 计算着色器 / GPU-Driven 管线）。

## 工具链

- **编译器**：CLion 自带 MinGW GCC 13.1.0（`D:/CLion 2025.3.1/bin/mingw/bin/`）
- **构建系统**：CMake + Ninja（CLion 自带）
- **C++ 标准**：C++23
- **依赖**：全部由 CMake `FetchContent` 自动下载（GLFW / GLAD / GLM / stb / Assimp）

构建命令：

```bash
"D:/CLion 2025.3.1/bin/cmake/win/x64/bin/cmake.exe" -S . -B cmake-build-debug -G Ninja \
    -DCMAKE_BUILD_TYPE=Debug \
    -DCMAKE_MAKE_PROGRAM="D:/CLion 2025.3.1/bin/ninja/win/x64/ninja.exe" \
    -DCMAKE_C_COMPILER="D:/CLion 2025.3.1/bin/mingw/bin/gcc.exe" \
    -DCMAKE_CXX_COMPILER="D:/CLion 2025.3.1/bin/mingw/bin/g++.exe" \
    -DFETCHCONTENT_UPDATES_DISCONNECTED=ON

"D:/CLion 2025.3.1/bin/cmake/win/x64/bin/cmake.exe" --build cmake-build-debug -j 4
```

为省去手敲这一长串参数，仓库根目录提供了 `build.ps1`：

```powershell
.\build.ps1                          # 配置 + 构建全部课程
.\build.ps1 lesson_23_23_instancing # 只构建指定目标
```

> **踩坑记录**：在 CLion 之外（例如纯 PowerShell / CI）构建时，必须把
> `D:\CLion 2025.3.1\bin\mingw\bin` 加入 `PATH`。否则 `g++` 能编译但找不到汇编器
> `as.exe`，报出的错误是 `cannot execute 'as': CreateProcess: No such file or directory`，
> 而 Ninja 只会显示一句没有任何诊断信息的 `subcommand failed`，极难定位。
> `build.ps1` 已经处理好这件事。

可执行文件输出到 `cmake-build-debug/lessons/`。

## 完整路线图（8 阶段）

### Stage 1 — 基础（✅ 已完成）
- L01 Hello Window — 窗口、上下文、渲染循环
- L02 Hello Triangle — VAO/VBO、着色器、glDrawArrays
- L03 Shaders + Textures — 顶点属性、纹理单元、混合
- L04 Transformations — 平移/旋转/缩放、MVP 矩阵
- L05 Coordinate Systems — 世界/观察/裁剪空间、深度测试
- L06 Camera — FPS 相机、鼠标视角、滚轮缩放

### Stage 2 — 光照（✅ 已完成）
- L07 Colors — 光照与颜色
- L08 Basic Lighting — 环境光/漫反射/镜面反射（Phong）
- L09 Materials — 材质属性
- L10 Lighting Maps — 漫反射/镜面反射贴图（程序化生成）
- L11 Light Casters — 定向光/点光源/聚光灯
- L12 Multiple Lights — 多光源合并

### Stage 3 — 模型加载（✅ 已完成）
- L13 Assimp — 加载 OBJ 模型、法线可视化、轨道相机环绕观察
- L14 Mesh — 网格类拆解：顶点/索引/VAO 统计，填充/线框/点三种绘制模式
- L15 Model — Model/Mesh/材质协同：贴图立方体 + 纯色球体的 Phong 光照

### Stage 4 — 高级 OpenGL（✅ 已完成）
- L16 Depth Testing — 深度缓冲精度、深度值可视化、z-fighting 与 polygon offset
- L17 Stencil Testing — 模板缓冲两遍法轮廓描边（`glStencilFunc/Op/Mask`）
- L18 Blending — alpha 裁剪（discard）vs alpha 混合、由远及近排序、`glDepthMask`
- L19 Face Culling — 绕行方向、`glCullFace/glFrontFace`、`gl_FrontFacing`、负缩放翻转绕行
- L20 Framebuffers — 离屏 FBO（颜色纹理 + 深度模板 RBO）、后处理卷积核、渲染分辨率解耦
- L21 Cubemaps — 天空盒三技巧（方向采样 / 剥离 view 平移 / z=w + `GL_LEQUAL`）、反射折射与菲涅尔
- L22 Geometry Shader — 法线可视化（三角形进、线段出）、爆炸效果、GS 的性能代价
- L23 Instancing — 逐个 draw / uniform 数组 / 实例化数组三条路径的帧率对比，`glVertexAttribDivisor`

### Stage 5 — 高级光照（✅ 已完成）
- L24 Normal Mapping — 切线空间 / TBN 基、Gram-Schmidt 再正交化、sRGB 与绿通道两大陷阱、CPU 从高度图求梯度生成法线贴图
- L25 Parallax Mapping — 简单视差 / 陡峭视差 / POM 三级演进、切线空间视线偏移、视差自阴影、高度图 vs 深度图取反
- L26 Shadow Mapping — 定向光两趟法、正交光空间矩阵、shadow acne 与固定/斜率偏移、peter-panning、PCF、深度图预览小窗
- L27 Point Shadows — 全向深度立方体贴图、逐面 6 趟 vs 几何着色器分层一趟、存线性距离、samplerCube 方向采样、20 方向采样盘 PCF
- L28 Normal Mapping + Shadows — 法线贴图与阴影组合、大/小尺度明暗线索叠加、bias 用几何法线而非扰动法线

### Stage 6 — PBR（基于物理的渲染）（✅ 已完成）
- L29 PBR Theory — 微表面理论与 Cook-Torrance BRDF、D/G/F 三项（GGX 分布 / Smith 几何遮蔽 / Schlick 菲涅尔）、金属工作流 F0=mix(0.04,albedo,metallic)、能量守恒 kD=(1-F)(1-metallic)、按键拆解 D/G/F/漫反射/镜面/法线六种调试视图
- L30 PBR Lighting — 7×7 金属度×粗糙度球阵、多旋转点光源、物理平方反比衰减、Reinhard 色调映射 + gamma 校正，直观呈现两个参数如何塑造表面
- L31 PBR IBL — split-sum 近似：裸 GL 逐面渲染预计算辐照度图（半球余弦卷积）/ 预滤波环境图（GGX 重要性采样 + Hammersley 逐 mip）/ BRDF LUT（RG16F），天空盒复用为环境图，IBL 开关对比
- L32 PBR Textured — Stage 6 收官：albedo/metallic/roughness 全部改为贴图采样 + 法线贴图扰动，直接光 + IBL 完整合流，gold 与 rusted_iron 两套真实材质，落实 sRGB（颜色）vs 线性（数据）加载陷阱

### Stage 7 — 计算与高级特性（✅ 已完成）
- L33 Compute Shaders — 计算着色器执行模型（工作组 / local_size / gl_GlobalInvocationID）、image2D 与 glBindImageTexture、工作组数向上取整与着色器内判越界、`GL_SHADER_IMAGE_ACCESS_BARRIER_BIT` 屏障、打印硬件计算上限，Mandelbrot 模式演示线程发散代价
- L34 SSBO — 100 万粒子全程 GPU 更新：std430 布局与 `length()`、SSBO vs UBO 容量对比、**顶点着色器直接用 `gl_VertexID` 索引 SSBO（无 VBO 无顶点属性）**、点精灵 + 加法混合、三种力场切换
- L35 Atomic Counters — 亮度直方图：`atomicAdd` vs 非原子写的竞态对照（打印丢失计数）、原子计数器 `atomic_uint` 与 SSBO 原子函数两套设施、`glClearBufferSubData` GPU 端清零、`glGetBufferSubData` 回读即管线停顿（现场计时）、直方图 256 柱全由 `gl_VertexID` 推导
- L36 Indirect Drawing — 三种网格合并进同一 VBO/EBO（`firstIndex`/`baseVertex` 定位）、`DrawElementsIndirectCommand` 五字段语义、`gl_DrawID` 索引 per-draw 数据、三条路径对比（N 次 draw / CPU 填命令 + MDI / 计算着色器生成命令 + MDI）、`GL_COMMAND_BARRIER_BIT`，chrono 量化 CPU 提交耗时
- L37 Bindless Textures — 纹理单元为何是批处理的天敌、句柄三步用法（取句柄 → 驻留 → 着色器内 `sampler2D(uvec2)` 构造）、句柄存 SSBO 由 `gl_InstanceID` 索引实现「一次实例化绘制画完 15 种材质」、句柄冻结采样器状态与非驻留即崩两大陷阱、**运行时检测 `GL_ARB_bindless_texture` 并回退到绑定式路径**
- L38 GPU-Driven Culling — Stage 7 收束：视锥平面提取（Gribb-Hartmann）与包围球保守测试、剔除结果两种输出（`instanceCount = 0` 打洞 vs `atomicAdd` 原子压缩）、`glMultiDrawElementsIndirectCount` + `GL_PARAMETER_BUFFER` 让**绘制数量也留在显存**、压缩后 `gl_DrawID` 失效改用 `gl_BaseInstance`、F 键冻结剔除视锥从外部验证剔除正确性

### Stage 8 — 综合与优化（✅ 已完成）
- L39 Deferred Rendering — G-Buffer 三附件布局（世界坐标 RGBA16F + 法线 + albedo/spec）与 alpha 通道标记背景像素、前向 vs 延迟同场景同光照的实时切换对比、光源体积半径反解（衰减降到 5/256 时截断）、`glBlitFramebuffer` 把深度拷进默认帧缓冲才能前向补画自发光灯泡、G-Buffer 必须 `GL_NEAREST`（延迟着色是逐像素一对一取值，线性过滤会在几何边缘混出不存在的表面）
- L40 Forward+ Rendering — 16×16 分块的两阶段管线：深度预通道 + 计算着色器逐块光照剔除、每块光照列表存 SSBO 由片元着色器按 `gl_FragCoord` 反算块索引读取、块内 min/max 深度求「深度切片」把远处光源也剔掉、`GL_SHADER_STORAGE_BARRIER_BIT` 的必要性、三条路径（朴素前向 / Forward+ / 延迟）在光源数扫描下的耗时曲线
- L41 Screen Space Effects — SSAO 完整实现（法线半球核 + 向原点聚集的 `scale=lerp(0.1,1,t²)` + 4×4 GL_REPEAT 噪声纹理 + rangeCheck + 匹配噪声周期的 4×4 均值模糊）、**AO 只乘环境项**（间接光可见度 ≠ 直接光可见度）、Bloom（MRT 顺手输出亮部零额外带宽、Rec.709 亮度权重、softmax 软阈值、分离式高斯 N²→2N、半分辨率 ping-pong 一举两得）、色调映射与 gamma 必须留到最后一个 pass（Reinhard / ACES 对比）
- L42 Multi-pass Pipeline — 7 个 pass 的显式管线表（`consumes`/`produces`/`ifDisabled` 字段 = RenderGraph 雏形）、整帧压缩成 `for (Pass& p : passes) if (p.enabled) p.run();`、F1~F7 逐个关掉 pass 现场观察画面如何降级、**按 X 复现经典 viewport 状态泄漏事故**（症状在合成 pass、病根在半分辨率的 bloom pass）、方向光 3×3 PCF 阴影 + SSAO + 点光源 SSBO 在同一个着色器里汇合
- L43 Performance Profiling — 自制 GPU 剖析器：深度 3 的查询环形缓冲 + `GL_QUERY_RESULT_AVAILABLE` 探测，做到零同步点；**`GL_TIME_ELAPSED` 不能嵌套**所以整帧跨度改用 `glQueryCounter(GL_TIMESTAMP)`；`ScopedGpuPass` RAII 防漏 endPass；按 F 复现「当帧读结果」制造的管线停顿；四个数字并排（逐 pass 之和 / 帧时间戳跨度 / CPU 提交耗时 / CPU 帧时间）区分 CPU 瓶颈、GPU 瓶颈与垂直同步；**受控实验旋钮**（分辨率缩放 / 光源数 / SSAO 采样数 / Bloom 轮数 / 物体数）让「延迟渲染的光照与场景复杂度无关」「屏幕空间效果只与分辨率有关」这些前面几课的结论第一次可以自己量出来

## 工程结构

```
opengl_project/
├── CMakeLists.txt              # 构建配置，FetchContent 依赖
├── common/                     # 共享工具库（opengl_common）
│   ├── Window.h/.cpp           # GLFW 窗口封装 + 回调
│   ├── Shader.h/.cpp           # GLSL 编译/链接 + 热重载
│   ├── Camera.h/.cpp           # FPS/轨道相机
│   ├── Texture.h/.cpp          # 纹理加载（stb_image）
│   ├── Mesh.h/.cpp             # 网格类（VAO/VBO/EBO）
│   ├── Model.h/.cpp            # Assimp 模型加载
│   ├── Geometry.h/.cpp         # 程序化网格生成器
│   ├── Framebuffer.h/.cpp      # FBO 封装（多颜色附件 MRT / 深度纹理 / 深度立方图）
│   └── Debug.h/.cpp            # GL 调试回调 + 错误检查
├── assets/                     # 外部资源（从 Stage 3 开始使用）
│   ├── shaders/                # 独立 .vert/.frag 文件（配合 gfx::Shader 热重载）
│   ├── models/                 # OBJ 示例模型（cube 含贴图、sphere 纯色）
│   └── tools/                  # generate_assets.py：程序化重新生成示例资源
├── stage1_fundamentals/        # Stage 1 课程（每课一个 main.cpp）
│   ├── 01_hello_window/
│   ├── 02_hello_triangle/
│   ├── 03_shaders_textures/
│   ├── 04_transformations/
│   ├── 05_coordinate_systems/
│   └── 06_camera/
├── stage2_lighting/            # Stage 2 课程
│   ├── 07_colors/
│   ├── 08_basic_lighting/
│   ├── 09_materials/
│   ├── 10_lighting_maps/
│   ├── 11_light_casters/
│   └── 12_multiple_lights/
├── stage3_model_loading/       # Stage 3 课程
│   ├── 13_assimp/
│   ├── 14_mesh/
│   └── 15_model/
├── stage4_advanced_opengl/     # Stage 4 课程
│   ├── 16_depth_testing/
│   ├── 17_stencil_testing/
│   ├── 18_blending/
│   ├── 19_face_culling/
│   ├── 20_framebuffers/
│   ├── 21_cubemaps/
│   ├── 22_geometry_shader/
│   └── 23_instancing/
├── stage5_advanced_lighting/   # Stage 5 课程
│   ├── 24_normal_mapping/
│   ├── 25_parallax_mapping/
│   ├── 26_shadow_mapping/
│   ├── 27_point_shadows/
│   └── 28_normal_mapping_shadows/
├── stage6_pbr/                 # Stage 6 课程
│   ├── 29_pbr_theory/
│   ├── 30_pbr_lighting/
│   ├── 31_pbr_ibl/
│   └── 32_pbr_textured/
├── stage7_compute/             # Stage 7 课程
│   ├── 33_compute_shaders/
│   ├── 34_ssbo/
│   ├── 35_atomic_counters/
│   ├── 36_indirect_drawing/
│   ├── 37_bindless_textures/
│   └── 38_gpu_driven_culling/
└── stage8_advanced_pipeline/   # Stage 8 课程
    ├── 39_deferred_rendering/
    ├── 40_forward_plus/
    ├── 41_screen_space_effects/
    ├── 42_multipass_pipeline/
    └── 43_performance_profiling/
```

## 设计原则

1. **每课独立可运行**：每节课是一个独立的可执行文件，按 ESC 退出。
2. **渐进式复杂度**：从硬编码顶点到程序化几何，从固定管线到可编程管线。
3. **共享工具库**：`opengl_common` 封装所有可复用的 GL 工具，避免每课重复样板代码。
4. **现代 OpenGL**：从 Core Profile 3.3 开始，逐步引入 4.x 特性（DSA、SSBO、计算着色器）。
5. **调试友好**：KHR_debug 输出、对象标签、GL_CHECK 宏、热重载。

## 着色器与资源组织方式

前两个阶段（L01–L12）的 GLSL 着色器**内联在各课的 main.cpp 中**（字符串字面量），
纹理也均为程序化生成（checkerboard 等），因此这两部分无需任何外部资源文件即可构建运行。
这是刻意的设计选择：先聚焦管线与光照概念，避免资源路径问题分散注意力。

从 Stage 3 开始使用 `assets/` 目录中的外部资源：

```
assets/
├── shaders/     # 各课的 GLSL 文件（运行时按 R 键热重载）
│   ├── normal_view / flat / model_phong   # Stage 3
│   ├── lit（.vert/.frag）                 # Stage 4 通用光照，L17–L23 复用
│   ├── blend / facing                     # L18 / L19 的专用片元着色器
│   ├── post（.vert/.frag）                # L20 后处理全屏 pass
│   ├── skybox / env_map                   # L21 天空盒与环境映射
│   ├── gs_pass / explode / normal_lines   # L22 几何着色器
│   ├── instanced / instanced_uniform      # L23 两种实例化数据供给方式
│   ├── normal_map（.vert/.frag）          # L24 法线贴图（TBN）
│   ├── parallax（.vert/.frag）            # L25 视差贴图（简单/陡峭/POM）
│   ├── shadow_depth / shadow_map          # L26 定向光阴影深度 pass 与着色 pass
│   ├── overlay_quad / depth_view          # L26 深度图预览小窗口
│   ├── point_depth(.vert/.geom/.frag)     # L27 点光源阴影深度 pass（逐面 / 分层）
│   ├── point_shadow（.vert/.frag）        # L27 点光源阴影主 pass（samplerCube）
│   ├── combined（.vert/.frag）            # L28 法线贴图 + 阴影组合
│   ├── pbr（.vert）                        # L29–L31 共享顶点（世界位置/法线/UV）
│   ├── pbr_theory / pbr_direct            # L29 调试拆解 / L30 球阵直接光 PBR
│   ├── cubemap / irradiance_convolution   # L31 逐面渲染 / 辐照度半球卷积
│   ├── prefilter / brdf_lut(.vert/.frag)  # L31 预滤波环境图 / BRDF LUT 积分
│   ├── pbr_ibl（.frag）                   # L31 直接光 + IBL 主 pass
│   ├── pbr_textured（.vert/.frag）        # L32 贴图材质 + 法线贴图 + IBL（带 TBN）
│   ├── compute_image（.comp）             # L33 计算着色器写 image2D（L35 复用作统计源）
│   ├── blit（.frag）                      # Stage 7 共用的全屏显示 pass（配 post.vert）
│   ├── particle_update（.comp）           # L34 100 万粒子 GPU 更新
│   ├── particle_render（.vert/.frag）     # L34 从 SSBO 取顶点的点精灵渲染
│   ├── histogram（.comp）                 # L35 亮度直方图 + 原子计数器
│   ├── histogram_draw（.vert/.frag）      # L35 256 柱直方图（顶点全由 gl_VertexID 推导）
│   ├── indirect（.vert/.frag）            # L36 gl_DrawID 索引 SSBO / 半兰伯特着色（L38 复用 frag）
│   ├── build_commands（.comp）            # L36 计算着色器生成间接绘制命令
│   ├── bindless（.vert/.frag）            # L37 gl_InstanceID 索引 SSBO / 无绑定纹理采样
│   ├── bindless_fallback（.frag）         # L37 绑定式对照与扩展缺失时的兜底
│   ├── cull（.comp）                      # L38 视锥剔除 + 命令压缩（atomicAdd）
│   ├── culled（.vert）                    # L38 gl_BaseInstance 索引物体数据
│   ├── gbuffer（.vert/.frag）             # L39 G-Buffer 几何 pass（L41–L43 全部复用）
│   ├── gbuffer_debug（.frag）             # L39 四分屏查看 G-Buffer 各通道
│   ├── deferred_lighting（.frag）         # L39 延迟光照 pass
│   ├── forward_lights（.frag）            # L39 朴素前向对照路径
│   ├── depth_only（.frag）                # L40 深度预通道（空片元着色器）
│   ├── light_cull（.comp）                # L40 16×16 分块光照剔除 + 深度切片
│   ├── forward_plus（.frag）              # L40 按块读光照列表的 Forward+ 着色
│   ├── ssao / ssao_blur（.frag）          # L41 SSAO 主 pass 与 4×4 均值模糊
│   ├── ssao_lighting（.frag）             # L41 延迟光照 + AO + MRT 亮部输出
│   ├── bloom_blur（.frag）                # L41 分离式高斯 ping-pong
│   ├── composite（.frag）                 # L41 合成：bloom 相加 → 曝光 → 色调映射 → gamma
│   ├── emissive_mrt（.frag）              # L41 自发光灯泡的 MRT 双输出
│   └── pipeline_lighting（.frag）         # L42/L43 光照 + PCF 阴影 + AO + 点光源汇合
├── models/      # cube（带棋盘格贴图）与 sphere（纯色材质）两个 OBJ 示例模型
├── textures/    # skybox（6 面）、pbr（gold / rusted_iron）、texgen（height / normal）
└── tools/       # generate_assets.py：零依赖脚本，可重新生成以上全部示例资源
```

课程代码会从可执行文件所在目录逐级向上查找 `assets/`，因此在 CLion 中直接运行
或在 `cmake-build-debug/` 下手动执行都能找到资源。如需重新生成示例模型与贴图：

```bash
python assets/tools/generate_assets.py
```

`gfx::Model` 支持完整的材质加载（albedo/normal/metallic/roughness/AO/emissive
贴图 + 标量回退值 + 纹理去重缓存），后续阶段可直接复用。

## 下一步

八个阶段（L01–L43）全部完成，43 个课程目标均通过编译链接验证。

路线图之外的自然延伸方向：SSR / TAA 等仍属屏幕空间家族的效果、CSM 级联阴影、
体积光与雾、Vulkan 或 OpenGL 与之对照的显式同步模型。这些都可以直接架在
Stage 8 的 pass 表与剖析器之上——L42 的管线结构就是为了让新 pass 插进来时
顺序、依赖、耗时都是显式可见的。

> **验证边界**：所有课程的验证止于编译链接。GLSL 在运行时才由驱动编译，
> 着色器语法、画面正确性与性能数字均未经实机运行确认。

> **IBL 教学局限**：Stage 6 的 IBL 直接复用现有天空盒 6 面 PNG（LDR）作为环境图，
> 并用裸 GL 管理预计算所需的 FBO / 颜色 cubemap 面附件（common 层 `Framebuffer`
> 暂不支持颜色 cubemap 面附件）。生产环境应改用 HDR equirectangular 环境图。

> **无绑定纹理的可用性**：`GL_ARB_bindless_texture` 至今仍是扩展而非核心特性
> （NVIDIA 支持良好，AMD 部分支持，Intel 桌面驱动基本不暴露）。L37 会在运行时
> 检测该扩展，不可用时自动退回绑定式路径并打印提示，课程仍可完整跑通。

每节课的既有约定（Stage 4 全程遵循，后续沿用）：
- 在 `assets/shaders/` 中放置对应的 GLSL 文件，而不是内联字符串
- 使用 `gfx::Shader` 的热重载功能（按 R 键重新编译着色器）
- 在 main.cpp 顶部注释中说明学习目标、原理、常见陷阱与操作方式
- 用数字键切换「开/关」或「多种模式」，让同一个程序内就能做 A/B 对比
- 新增课程目录后，必须把它追加到 `CMakeLists.txt` 的 `OPENGL_LESSONS` 列表，
  否则源文件存在也不会被构建（L16 曾经就是这个状态）
