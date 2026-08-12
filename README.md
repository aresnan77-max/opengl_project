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

### Stage 4 — 高级 OpenGL（🔜 规划中）
- L16 Depth Testing — 深度缓冲细节
- L17 Stencil Testing — 模板缓冲（轮廓描边）
- L18 Blending — 透明物体混合
- L19 Face Culling — 背面剔除
- L20 Framebuffers — 离屏渲染、后处理
- L21 Cubemaps — 天空盒、环境反射
- L22 Geometry Shader — 法线可视化、爆炸效果
- L23 Instancing — 实例化渲染（百万级物体）

### Stage 5 — 高级光照（🔜 规划中）
- L24 Normal Mapping — 法线贴图
- L25 Parallax Mapping — 视差贴图
- L26 Shadow Mapping — 阴影贴图（定向/点光源）
- L27 Point Shadows — 点光源阴影（立方体贴图）
- L28 Normal Mapping + Shadows — 组合技术

### Stage 6 — PBR（基于物理的渲染）（🔜 规划中）
- L29 PBR Theory — 微表面理论、BRDF
- L30 PBR Lighting — 直接光照 PBR
- L31 PBR IBL — 基于图像的光照（辐照度/预滤波卷积）
- L32 PBR Textured — 完整 PBR 材质管线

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
└── stage3_model_loading/       # Stage 3 课程
    ├── 13_assimp/
    ├── 14_mesh/
    └── 15_model/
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
├── shaders/     # normal_view / flat / model_phong 三对着色器（运行时按 R 键热重载）
├── models/      # cube（带棋盘格贴图）与 sphere（纯色材质）两个 OBJ 示例模型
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

Stage 4（高级 OpenGL）是下一阶段的工作。每节课都会：
- 在 `assets/shaders/` 中放置对应的 GLSL 文件
- 使用 `gl::Shader` 的热重载功能（按 R 键重新编译着色器）
- 在 main.cpp 顶部注释中说明学习目标、原理、操作建议
