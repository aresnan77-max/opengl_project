// =============================================================================
// 第 36 课 — 间接绘制（Indirect Drawing）：把绘制命令交给 GPU
// =============================================================================
//
// 学习目标：
//   * 理解「绘制命令」本身也可以是显存里的数据。glMultiDrawElementsIndirect
//     从一个缓冲里读取 N 条 DrawElementsIndirectCommand，一次调用画 N 批几何。
//   * 掌握 gl_DrawID：一次多绘制里各条命令用它索引自己的实例数据（SSBO）。
//   * 掌握把多个网格合并进同一组 VBO/EBO 的做法，用 firstIndex / baseVertex
//     在其中定位——这是间接绘制能成立的前提（一次调用只能绑一套缓冲）。
//   * 量化三条路径的 CPU 开销差异，理解「draw call 瓶颈」到底瓶在哪。
//
// 三种绘制路径（数字键切换，画面完全相同）：
//   1. 逐个绘制    N 次 (setUniform + glDrawElementsBaseVertex)
//                  CPU 开销与 N 成正比，是传统渲染器的典型瓶颈。
//   2. 间接绘制    CPU 填好命令缓冲 → 1 次 glMultiDrawElementsIndirect
//                  CPU 只发 1 条 GL 命令，但仍要每帧写 N 条命令数据。
//   3. GPU 生成命令 计算着色器写命令缓冲 → 1 次间接绘制
//                  CPU 完全不接触命令数据，开销与 N **无关**。
//
// DrawElementsIndirectCommand 的字段（顺序与类型必须逐字对应 GL 规范）：
//   struct { uint count, instanceCount, firstIndex, baseVertex, baseInstance; }
//   * count        —— 画多少个索引
//   * instanceCount—— 画多少个实例；**填 0 就等于跳过这条命令**，
//                     GPU 端剔除正是靠它实现的（见 L38）
//   * firstIndex   —— 从 EBO 的第几个索引开始（单位是索引个数，不是字节）
//   * baseVertex   —— 每个索引值都加上这个偏移，用于在合并的 VBO 中定位
//   * baseInstance —— 实例属性的起始编号
//
// 常见陷阱：
//   * **firstIndex 的单位是索引个数**，baseVertex 的单位是顶点个数，
//     两者都不是字节。误乘 sizeof 会画出一团乱麻但不报任何错误。
//   * 间接绘制**不做**参数校验：命令里的范围越界不会报 GL 错误，
//     只会读到垃圾顶点甚至崩驱动。填命令时要格外小心。
//   * 计算着色器写完命令缓冲后必须插 GL_COMMAND_BARRIER_BIT 屏障，
//     这个屏障位专门用于「缓冲将被当作间接命令读取」的场景。
//
// 操作方式：
//   1/2/3       — 切换绘制路径（观察标题栏与控制台的 CPU 耗时）
//   +/-         — 增减物体数量
//   鼠标 + WASD  — 移动视角，滚轮缩放
//   ESC         — 退出
// =============================================================================

#include "Camera.h"
#include "Debug.h"
#include "Geometry.h"
#include "Mesh.h"
#include "Shader.h"
#include "Window.h"

#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

namespace {

constexpr int kMaxObjects = 20000;
constexpr int kLocalSize  = 64;   // 必须与 build_commands.comp 一致

/// 与 GL 规范里的 DrawElementsIndirectCommand 逐字对应。
/// 字段顺序**不能**改动——GPU 是按固定偏移读这 20 个字节的。
struct DrawElementsIndirectCommand {
    GLuint count;
    GLuint instanceCount;
    GLuint firstIndex;
    GLuint baseVertex;
    GLuint baseInstance;
};
static_assert(sizeof(DrawElementsIndirectCommand) == 20,
              "间接命令必须是紧凑的 5 个 uint");

/// 合并缓冲中某个网格的位置。pad 用来凑齐 std430 的 16 字节对齐。
struct MeshRange {
    GLuint firstIndex;
    GLuint indexCount;
    GLuint baseVertex;
    GLuint pad = 0;
};
static_assert(sizeof(MeshRange) == 16, "MeshRange 需按 16 字节对齐匹配 std430");

/// 每个物体的实例数据，由 gl_DrawID 索引。
struct ObjectData {
    glm::mat4 model;
    glm::vec4 color;
};
static_assert(sizeof(ObjectData) == 80, "ObjectData 布局需与 GLSL std430 一致");

std::string findAssetsRoot() {
    namespace fs = std::filesystem;
    fs::path dir = fs::current_path();
    for (int i = 0; i < 6; ++i) {
        const fs::path candidate = dir / "assets";
        if (fs::exists(candidate) && fs::is_directory(candidate)) return candidate.string();
        if (!dir.has_parent_path()) break;
        dir = dir.parent_path();
    }
    std::fprintf(stderr, "[L36] 找不到 assets 目录\n");
    return "assets";
}

const char* modeName(int mode) {
    switch (mode) {
        case 0:  return "逐个绘制 (N 次 draw call)";
        case 1:  return "间接绘制 (CPU 填命令, 1 次 draw call)";
        default: return "GPU 生成命令 (1 次 dispatch + 1 次 draw call)";
    }
}

}  // namespace

int main() {
    gfx::Window window({"L36 — 间接绘制", 1280, 720});
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    const std::string assets = findAssetsRoot();
    const std::string sh = assets + "/shaders/";

    gfx::Shader shader(sh + "indirect.vert", sh + "indirect.frag");
    gfx::Shader builder = gfx::Shader::computeFromFile(sh + "build_commands.comp");
    if (!shader.valid() || !builder.valid()) return 1;

    // =========================================================================
    // 把三种网格合并进同一组 VBO/EBO
    // =========================================================================
    // 这是间接绘制的前提：一次 glMultiDrawElementsIndirect 只有一个 VAO，
    // 所有命令都从这套缓冲里取几何，靠 firstIndex/baseVertex 区分。
    const std::array<gfx::MeshData, 3> sources = {
        gfx::geometry::cube(0.8f),
        gfx::geometry::sphere(0.45f, 16, 10),
        gfx::geometry::torus(0.38f, 0.16f, 20, 10),
    };

    std::vector<gfx::Vertex> allVertices;
    std::vector<GLuint>     allIndices;
    std::vector<MeshRange>  ranges;

    for (const auto& src : sources) {
        MeshRange r{};
        // firstIndex 的单位是**索引个数**；baseVertex 的单位是**顶点个数**。
        r.firstIndex = static_cast<GLuint>(allIndices.size());
        r.indexCount = static_cast<GLuint>(src.indices.size());
        r.baseVertex = static_cast<GLuint>(allVertices.size());
        ranges.push_back(r);

        // 索引**原样**追加，不做任何偏移修正——偏移由 baseVertex 在绘制时
        // 由硬件加上。这正是 baseVertex 存在的意义：同一份索引数据可以被
        // 复用到缓冲的任意位置。
        allVertices.insert(allVertices.end(), src.vertices.begin(), src.vertices.end());
        allIndices.insert(allIndices.end(), src.indices.begin(), src.indices.end());
    }
    std::printf("[L36] 合并几何: %zu 顶点, %zu 索引, %zu 种网格\n",
                allVertices.size(), allIndices.size(), ranges.size());

    GLuint vao = 0, vbo = 0, ebo = 0;
    glGenVertexArrays(1, &vao);
    glGenBuffers(1, &vbo);
    glGenBuffers(1, &ebo);
    glBindVertexArray(vao);

    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER,
                 static_cast<GLsizeiptr>(allVertices.size() * sizeof(gfx::Vertex)),
                 allVertices.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER,
                 static_cast<GLsizeiptr>(allIndices.size() * sizeof(GLuint)),
                 allIndices.data(), GL_STATIC_DRAW);

    // 顶点布局与 gfx::Vertex 一致（位置/法线/UV/切线/副切线）。
    // 本课的着色器只用到前两个，但布局保持统一便于与其他课复用。
    const auto stride = static_cast<GLsizei>(sizeof(gfx::Vertex));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride,
                          reinterpret_cast<void*>(offsetof(gfx::Vertex, position)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride,
                          reinterpret_cast<void*>(offsetof(gfx::Vertex, normal)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride,
                          reinterpret_cast<void*>(offsetof(gfx::Vertex, texCoord)));
    glBindVertexArray(0);
    gfx::labelObject(GL_VERTEX_ARRAY, "L36.mergedVAO", vao);

    // =========================================================================
    // 实例数据 SSBO（binding 0）
    // =========================================================================
    std::vector<ObjectData> objects(kMaxObjects);
    {
        std::mt19937 rng(7788);
        std::uniform_real_distribution<float> pos(-1.0f, 1.0f);
        std::uniform_real_distribution<float> hue(0.0f, 1.0f);
        for (auto& o : objects) {
            const glm::vec3 p(pos(rng) * 30.0f, pos(rng) * 18.0f, pos(rng) * 30.0f);
            o.model = glm::translate(glm::mat4(1.0f), p);
            // 简单的 HSV→RGB 近似，让颜色分布好看且区分度高。
            const float h = hue(rng);
            o.color = glm::vec4(0.5f + 0.5f * std::cos(6.2832f * h),
                                0.5f + 0.5f * std::cos(6.2832f * (h + 0.33f)),
                                0.5f + 0.5f * std::cos(6.2832f * (h + 0.67f)), 1.0f);
        }
    }

    GLuint objectSsbo = 0;
    glGenBuffers(1, &objectSsbo);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, objectSsbo);
    glBufferData(GL_SHADER_STORAGE_BUFFER,
                 static_cast<GLsizeiptr>(objects.size() * sizeof(ObjectData)),
                 objects.data(), GL_STATIC_DRAW);
    gfx::labelObject(GL_BUFFER, "L36.objectSSBO", objectSsbo);

    // =========================================================================
    // 命令缓冲（GL_DRAW_INDIRECT_BUFFER，同时也当 SSBO 给计算着色器写）
    // =========================================================================
    // 同一个缓冲对象可以绑到多个不同的目标上——这里既是「间接命令来源」，
    // 又是「计算着色器的存储缓冲」。缓冲对象本身不区分用途，用途由绑定点决定。
    GLuint cmdBuffer = 0;
    glGenBuffers(1, &cmdBuffer);
    glBindBuffer(GL_DRAW_INDIRECT_BUFFER, cmdBuffer);
    glBufferData(GL_DRAW_INDIRECT_BUFFER,
                 kMaxObjects * static_cast<GLsizeiptr>(sizeof(DrawElementsIndirectCommand)),
                 nullptr, GL_DYNAMIC_DRAW);
    gfx::labelObject(GL_BUFFER, "L36.commandBuffer", cmdBuffer);

    // 网格范围表（binding 2），供计算着色器查询每种网格的位置。
    GLuint rangeSsbo = 0;
    glGenBuffers(1, &rangeSsbo);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, rangeSsbo);
    glBufferData(GL_SHADER_STORAGE_BUFFER,
                 static_cast<GLsizeiptr>(ranges.size() * sizeof(MeshRange)),
                 ranges.data(), GL_STATIC_DRAW);
    gfx::labelObject(GL_BUFFER, "L36.meshRanges", rangeSsbo);

    // CPU 侧命令的暂存区（模式 2 用），预分配避免每帧堆分配。
    std::vector<DrawElementsIndirectCommand> cpuCommands(kMaxObjects);

    // =========================================================================
    // 相机与交互
    // =========================================================================
    gfx::Camera camera(glm::vec3(0.0f, 0.0f, 55.0f), glm::vec3(0.0f, 1.0f, 0.0f),
                      -90.0f, 0.0f);
    camera.setMovementSpeed(25.0f);

    int mode        = 2;
    int objectCount = 5000;

    window.setKeyCallback([&](int key, int, int action, int) {
        if (action != GLFW_PRESS) return;
        if (key == GLFW_KEY_ESCAPE) glfwSetWindowShouldClose(window.handle(), GLFW_TRUE);
        if (key == GLFW_KEY_1) { mode = 0; std::printf("[L36] 路径: %s\n", modeName(0)); }
        if (key == GLFW_KEY_2) { mode = 1; std::printf("[L36] 路径: %s\n", modeName(1)); }
        if (key == GLFW_KEY_3) { mode = 2; std::printf("[L36] 路径: %s\n", modeName(2)); }
        if (key == GLFW_KEY_EQUAL || key == GLFW_KEY_KP_ADD) {
            objectCount = std::min(objectCount * 2, kMaxObjects);
            std::printf("[L36] 物体数: %d\n", objectCount);
        }
        if (key == GLFW_KEY_MINUS || key == GLFW_KEY_KP_SUBTRACT) {
            objectCount = std::max(objectCount / 2, 10);
            std::printf("[L36] 物体数: %d\n", objectCount);
        }
    });

    double lastX = window.width() / 2.0, lastY = window.height() / 2.0;
    bool firstMouse = true;
    window.setMouseMoveCallback([&](double x, double y) {
        if (firstMouse) { lastX = x; lastY = y; firstMouse = false; return; }
        camera.processMouse(static_cast<float>(x - lastX), static_cast<float>(lastY - y));
        lastX = x; lastY = y;
    });
    window.setScrollCallback([&](double, double yo) {
        camera.processScroll(static_cast<float>(yo));
    });

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);

    // CPU 端耗时的滑动平均。只测「提交命令」这一段，不含 GPU 执行时间——
    // 我们要量化的正是 CPU 提交开销。
    double avgCpuMs = 0.0;
    int    frame    = 0;

    window.setFrameCallback([&](float dt) {
        gfx::Camera::Movement m = gfx::Camera::Movement::None;
        if (window.isKeyDown(GLFW_KEY_W)) m |= gfx::Camera::Movement::Forward;
        if (window.isKeyDown(GLFW_KEY_S)) m |= gfx::Camera::Movement::Back;
        if (window.isKeyDown(GLFW_KEY_A)) m |= gfx::Camera::Movement::Left;
        if (window.isKeyDown(GLFW_KEY_D)) m |= gfx::Camera::Movement::Right;
        camera.processKeyboard(m, dt);

        glViewport(0, 0, window.width(), window.height());
        glClearColor(0.04f, 0.05f, 0.07f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        shader.use();
        shader.setMat4("uView", camera.viewMatrix());
        shader.setMat4("uProjection", camera.projectionMatrix(window.aspect()));
        shader.setVec3("uCamPos", camera.position());
        shader.setVec3("uLightDir", glm::normalize(glm::vec3(-0.4f, -1.0f, -0.3f)));

        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, objectSsbo);
        glBindVertexArray(vao);

        const auto t0 = std::chrono::high_resolution_clock::now();

        if (mode == 0) {
            // ============ 路径 1：逐个绘制 ============
            // 每个物体一次 uniform 更新 + 一次 draw call。
            // N 次驱动往返，CPU 开销与 N 成正比——这就是 draw call 瓶颈。
            gfx::pushDebugGroup("L36.individual");
            shader.setBool("uUseDrawID", false);
            for (int i = 0; i < objectCount; ++i) {
                const MeshRange& r = ranges[static_cast<size_t>(i) % ranges.size()];
                shader.setInt("uObjectIndex", i);
                glDrawElementsBaseVertex(
                    GL_TRIANGLES, static_cast<GLsizei>(r.indexCount), GL_UNSIGNED_INT,
                    reinterpret_cast<void*>(static_cast<uintptr_t>(r.firstIndex) * sizeof(GLuint)),
                    static_cast<GLint>(r.baseVertex));
            }
            gfx::popDebugGroup();
        } else {
            shader.setBool("uUseDrawID", true);

            if (mode == 1) {
                // ============ 路径 2：CPU 填命令 + 一次间接绘制 ============
                gfx::pushDebugGroup("L36.indirect_cpu");
                for (int i = 0; i < objectCount; ++i) {
                    const MeshRange& r = ranges[static_cast<size_t>(i) % ranges.size()];
                    cpuCommands[static_cast<size_t>(i)] = {
                        r.indexCount, 1u, r.firstIndex, r.baseVertex, 0u};
                }
                glBindBuffer(GL_DRAW_INDIRECT_BUFFER, cmdBuffer);
                glBufferSubData(
                    GL_DRAW_INDIRECT_BUFFER, 0,
                    static_cast<GLsizeiptr>(objectCount * sizeof(DrawElementsIndirectCommand)),
                    cpuCommands.data());
                gfx::popDebugGroup();
            } else {
                // ============ 路径 3：GPU 生成命令 ============
                gfx::pushDebugGroup("L36.build_commands");
                builder.use();
                builder.setUint("uObjectCount", static_cast<unsigned>(objectCount));
                builder.setUint("uMeshCount", static_cast<unsigned>(ranges.size()));
                // 同一个 cmdBuffer 这次以 SSBO 身份绑定，供计算着色器写入。
                glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, cmdBuffer);
                glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, rangeSsbo);
                builder.dispatch(
                    static_cast<GLuint>((objectCount + kLocalSize - 1) / kLocalSize), 1, 1);

                // GL_COMMAND_BARRIER_BIT 专用于「这块缓冲接下来要被当作
                // 间接绘制命令读取」。用 SHADER_STORAGE_BARRIER_BIT 替代它
                // 在规范上是不够的——这是间接绘制最隐蔽的坑之一。
                glMemoryBarrier(GL_COMMAND_BARRIER_BIT);
                gfx::popDebugGroup();

                // 计算着色器换过 program，绘制前要切回来。
                shader.use();
            }

            // ============ 一次调用画完所有物体 ============
            gfx::pushDebugGroup("L36.multidraw");
            glBindBuffer(GL_DRAW_INDIRECT_BUFFER, cmdBuffer);
            glMultiDrawElementsIndirect(GL_TRIANGLES, GL_UNSIGNED_INT,
                                        nullptr,            // 偏移 0：从缓冲开头读
                                        objectCount,        // 读多少条命令
                                        0);                 // stride 0 = 命令紧密排列
            gfx::popDebugGroup();
        }

        const auto t1 = std::chrono::high_resolution_clock::now();
        const double cpuMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
        avgCpuMs = (frame == 0) ? cpuMs : avgCpuMs * 0.95 + cpuMs * 0.05;

        glBindVertexArray(0);

        if (++frame % 60 == 0) {
            char title[220];
            std::snprintf(title, sizeof(title),
                          "L36 — 间接绘制 | %s | %d 物体 | CPU 提交 %.3f ms | %.1f FPS",
                          modeName(mode), objectCount, avgCpuMs,
                          dt > 0.0f ? 1.0f / dt : 0.0f);
            glfwSetWindowTitle(window.handle(), title);
        }
    });

    std::printf("[L36] 三条路径画面完全相同，请对比标题栏里的「CPU 提交」耗时。\n");
    std::printf("[L36] 按 + 把物体数翻倍：路径 1 的耗时线性上涨，路径 3 几乎不动。\n");
    window.run();

    glDeleteVertexArrays(1, &vao);
    glDeleteBuffers(1, &vbo);
    glDeleteBuffers(1, &ebo);
    glDeleteBuffers(1, &objectSsbo);
    glDeleteBuffers(1, &cmdBuffer);
    glDeleteBuffers(1, &rangeSsbo);
    return 0;
}
