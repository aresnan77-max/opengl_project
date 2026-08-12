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

### Stage 7 — 计算与高级特性（🔜 规划中）
- L33 Compute Shaders — GPU 通用计算
- L34 SSBO — 着色器存储缓冲对象
- L35 Atomic Counters — GPU 原子计数
- L36 Indirect Drawing — 间接绘制
- L37 Bindless Textures — 无绑定纹理
- L38 GPU-Driven Culling — GPU 端视锥剔除

### Stage 8 — 综合与优化（🔜 规划中）
- L39 Deferred Rendering — 延迟渲染管线（G-Buffer）
- L40 Forward+ Rendering — 前向+ 光照剔除
- L41 Screen Space Effects — SSAO/Bloom/SSR/TAA
- L42 Multi-pass Pipeline — 阴影/光照/后处理多遍管线
- L43 Performance Profiling — GPU 性能分析与优化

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
│   └── Debug.h/.cpp            # GL 调试回调 + 错误检查
├── assets/                     # 外部资源（从 Stage 3 开始使用）
│   ├── shaders/                # 独立 .vert/.frag 文件（配合 gl::Shader 热重载）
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
└── stage6_pbr/                 # Stage 6 课程
    ├── 29_pbr_theory/
    ├── 30_pbr_lighting/
    ├── 31_pbr_ibl/
    └── 32_pbr_textured/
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
│   └── pbr_textured（.vert/.frag）        # L32 贴图材质 + 法线贴图 + IBL（带 TBN）
├── models/      # cube（带棋盘格贴图）与 sphere（纯色材质）两个 OBJ 示例模型
├── textures/    # skybox（6 面）、pbr（gold / rusted_iron）、texgen（height / normal）
└── tools/       # generate_assets.py：零依赖脚本，可重新生成以上全部示例资源
```

课程代码会从可执行文件所在目录逐级向上查找 `assets/`，因此在 CLion 中直接运行
或在 `cmake-build-debug/` 下手动执行都能找到资源。如需重新生成示例模型与贴图：

```bash
python assets/tools/generate_assets.py
```

`gl::Model` 支持完整的材质加载（albedo/normal/metallic/roughness/AO/emissive
贴图 + 标量回退值 + 纹理去重缓存），后续阶段可直接复用。

## 下一步

Stage 7（计算与高级特性，L33–L38）是下一阶段的工作，将从计算着色器、SSBO、
原子计数一路推进到间接绘制、无绑定纹理与 GPU 端剔除。

> **IBL 教学局限**：Stage 6 的 IBL 直接复用现有天空盒 6 面 PNG（LDR）作为环境图，
> 并用裸 GL 管理预计算所需的 FBO / 颜色 cubemap 面附件（common 层 `Framebuffer`
> 暂不支持颜色 cubemap 面附件）。生产环境应改用 HDR equirectangular 环境图。

每节课的既有约定（Stage 4 全程遵循，后续沿用）：
- 在 `assets/shaders/` 中放置对应的 GLSL 文件，而不是内联字符串
- 使用 `gl::Shader` 的热重载功能（按 R 键重新编译着色器）
- 在 main.cpp 顶部注释中说明学习目标、原理、常见陷阱与操作方式
- 用数字键切换「开/关」或「多种模式」，让同一个程序内就能做 A/B 对比
- 新增课程目录后，必须把它追加到 `CMakeLists.txt` 的 `OPENGL_LESSONS` 列表，
  否则源文件存在也不会被构建（L16 曾经就是这个状态）
