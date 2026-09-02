// =============================================================================
// 第 38 课 — GPU 驱动剔除（GPU-Driven Culling）：让 GPU 决定画什么
// =============================================================================
//
// 学习目标：
//   * 掌握视锥平面的提取（从 view-projection 矩阵直接拆出 6 个平面）与
//     包围球测试，理解剔除算法「宁可多画，不可少画」的保守性要求。
//   * 掌握在计算着色器里做剔除并生成绘制命令的两种输出方式：
//     打洞（instanceCount = 0）与原子压缩（atomicAdd 抢槽位）。
//   * 掌握 glMultiDrawElementsIndirectCount + GL_PARAMETER_BUFFER：
//     **绘制数量也放在显存里**，CPU 全程不需要知道有多少物体可见。
//   * 掌握 gl_BaseInstance 的妙用：压缩后命令顺序被打乱，靠它把物体索引
//     随命令一起传给顶点着色器。
//   * 量化对比 CPU 剔除与 GPU 剔除，理解 GPU 驱动渲染省下的到底是什么。
//
// 这一课是 Stage 7 的收束，把前五课拼成一条闭环：
//   物体数据在 SSBO（L34）→ 计算着色器做剔除（L33）→ 原子操作压缩列表
//   （L35）→ 结果就是间接绘制命令（L36）→ 材质无需绑定（L37）
//   于是每帧 CPU 只发「清零 + 派发 + 绘制」三条命令，与物体数量**无关**。
//
// 四种路径（数字键切换）：
//   1. 不剔除          CPU 填满 N 条命令，全部提交
//   2. CPU 剔除        CPU 逐个做视锥测试，只填可见的命令
//   3. GPU 剔除 + 压缩  计算着色器筛选并原子追加，数量由参数缓冲提供
//   4. GPU 剔除 + 打洞  计算着色器把不可见的 instanceCount 写 0
//
// 关键教学开关 —— F 键冻结剔除视锥：
//   冻结后剔除仍按旧视锥计算，但画面按当前相机渲染。于是可以把相机拉出去
//   «从外面看» 剔除的效果：被剔掉的物体形成一个和旧视锥吻合的空洞。
//   这是验证剔除是否正确最直观的手段，也是排查剔除 bug 的标准工具。
//
// 常见陷阱：
//   * 视锥平面必须**归一化**（除以法线长度），否则 dot + w 不是真实距离，
//     与半径比较就失去意义，表现为「近处物体被误剔」。
//   * 剔除测试的不等号方向搞反 → 只剩视锥外的物体被画出来，非常显眼；
//     但如果只是«略微»过严（比如漏了半径），表现是画面边缘物体闪烁消失，
//     这类 bug 极难发现，务必用 F 键冻结视锥来验证。
//   * 压缩模式下 **gl_DrawID 失效**：第 k 条命令不再对应第 k 个物体。
//     忘了这一点会画出「物体位置乱跳」的画面（见 culled.vert 的说明）。
//   * 计数缓冲每帧必须清零，且清零要用 GPU 端的 glClearBufferSubData；
//     忘记清零则可见数逐帧累加，很快越界读到垃圾命令。
//   * 参数缓冲的读取也归 GL_COMMAND_BARRIER_BIT 管——写完计数就得插屏障。
//
// 操作方式：
//   1/2/3/4     — 切换剔除路径
//   F           — 冻结/解冻剔除视锥（冻结后可拉远相机观察剔除效果）
//   +/-         — 增减物体数量
//   鼠标 + WASD  — 移动视角，滚轮缩放
//   R           — 热重载着色器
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

constexpr int kMaxObjects = 40000;
constexpr int kLocalSize  = 64;   // 必须与 cull.comp 一致

struct DrawElementsIndirectCommand {
    GLuint count;
    GLuint instanceCount;
    GLuint firstIndex;
    GLuint baseVertex;
    GLuint baseInstance;
};
static_assert(sizeof(DrawElementsIndirectCommand) == 20,
              "间接命令必须是紧凑的 5 个 uint");

struct MeshRange {
    GLuint firstIndex;
    GLuint indexCount;
    GLuint baseVertex;
    GLuint pad = 0;
};
static_assert(sizeof(MeshRange) == 16, "MeshRange 需按 16 字节对齐匹配 std430");

/// 与 cull.comp / culled.vert 里的 ObjectData 逐字节对应。
struct ObjectData {
    glm::mat4 model;
    glm::vec4 color;
    glm::vec4 bounds;   // xyz = 世界包围球心，w = 半径
};
static_assert(sizeof(ObjectData) == 96, "ObjectData 布局需与 GLSL std430 一致");

/// 从 view-projection 矩阵直接提取六个视锥平面（Gribb-Hartmann 方法）。
///
/// 原理：裁剪空间里，可见性条件是 -w <= x,y,z <= w。把 clip = M * world
/// 展开，例如 x + w >= 0 就等价于 (row3 + row0) · world >= 0——这正好是
/// 一个平面方程，且法线指向视锥内侧。六个不等式给出六个平面。
///
/// 最后必须归一化：把 (a,b,c,d) 整体除以 |(a,b,c)|，这样 dot(n,p) + d
/// 才是点到平面的**真实距离**，才能直接与包围球半径比较。
std::array<glm::vec4, 6> extractFrustumPlanes(const glm::mat4& m) {
    // glm 是列主序，m[c][r]；这里需要按「行」取，所以手动组装。
    auto row = [&m](int r) {
        return glm::vec4(m[0][r], m[1][r], m[2][r], m[3][r]);
    };
    const glm::vec4 r0 = row(0), r1 = row(1), r2 = row(2), r3 = row(3);

    std::array<glm::vec4, 6> planes = {
        r3 + r0,   // left
        r3 - r0,   // right
        r3 + r1,   // bottom
        r3 - r1,   // top
        r3 + r2,   // near
        r3 - r2,   // far
    };
    for (glm::vec4& p : planes) {
        const float len = glm::length(glm::vec3(p));
        if (len > 0.0f) p /= len;
    }
    return planes;
}

/// 与 cull.comp 里完全相同的测试逻辑，用于 CPU 剔除路径做对照。
/// 两边算法一致，可见数量才有可比性——若两条路径给出的可见数不同，
/// 说明其中一边写错了，这本身就是一个很有用的自检。
bool sphereInFrustum(const std::array<glm::vec4, 6>& planes, const glm::vec4& bounds) {
    for (const glm::vec4& p : planes) {
        if (glm::dot(glm::vec3(p), glm::vec3(bounds)) + p.w < -bounds.w) return false;
    }
    return true;
}

std::string findAssetsRoot() {
    namespace fs = std::filesystem;
    fs::path dir = fs::current_path();
    for (int i = 0; i < 6; ++i) {
        const fs::path candidate = dir / "assets";
        if (fs::exists(candidate) && fs::is_directory(candidate)) return candidate.string();
        if (!dir.has_parent_path()) break;
        dir = dir.parent_path();
    }
    std::fprintf(stderr, "[L38] 找不到 assets 目录\n");
    return "assets";
}

const char* modeName(int mode) {
    switch (mode) {
        case 0:  return "不剔除";
        case 1:  return "CPU 剔除";
        case 2:  return "GPU 剔除 + 压缩";
        default: return "GPU 剔除 + 打洞";
    }
}

}  // namespace

int main() {
    gfx::Window window({"L38 — GPU 驱动剔除", 1280, 720});
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    const std::string assets = findAssetsRoot();
    const std::string sh = assets + "/shaders/";

    gfx::Shader shader(sh + "culled.vert", sh + "indirect.frag");
    gfx::Shader culler = gfx::Shader::computeFromFile(sh + "cull.comp");
    if (!shader.valid() || !culler.valid()) return 1;

    // =========================================================================
    // 合并几何（与 L36 相同的做法）
    // =========================================================================
    const std::array<gfx::MeshData, 3> sources = {
        gfx::geometry::cube(0.8f),
        gfx::geometry::sphere(0.45f, 16, 10),
        gfx::geometry::torus(0.38f, 0.16f, 20, 10),
    };

    std::vector<gfx::Vertex> allVertices;
    std::vector<GLuint>     allIndices;
    std::vector<MeshRange>  ranges;
    std::vector<float>      meshRadii;   // 每种网格的包围球半径

    for (const auto& src : sources) {
        MeshRange r{};
        r.firstIndex = static_cast<GLuint>(allIndices.size());
        r.indexCount = static_cast<GLuint>(src.indices.size());
        r.baseVertex = static_cast<GLuint>(allVertices.size());
        ranges.push_back(r);

        // 半径**从顶点实测**，而不是凭几何参数估算。剔除的正确性完全
        // 依赖包围体不小于实际几何——手算一旦偏小，边缘物体就会被错杀。
        float radius = 0.0f;
        for (const gfx::Vertex& v : src.vertices) {
            radius = std::max(radius, glm::length(v.position));
        }
        meshRadii.push_back(radius);

        allVertices.insert(allVertices.end(), src.vertices.begin(), src.vertices.end());
        allIndices.insert(allIndices.end(), src.indices.begin(), src.indices.end());
    }
    std::printf("[L38] 合并几何: %zu 顶点, %zu 索引, %zu 种网格 (半径 %.3f / %.3f / %.3f)\n",
                allVertices.size(), allIndices.size(), ranges.size(),
                meshRadii[0], meshRadii[1], meshRadii[2]);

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

    // 只启用位置与法线：本课的 VAO 里**没有任何实例化属性**
    // （divisor > 0），所以 baseInstance 可以安全地当自定义载荷用。
    const auto stride = static_cast<GLsizei>(sizeof(gfx::Vertex));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride,
                          reinterpret_cast<void*>(offsetof(gfx::Vertex, position)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride,
                          reinterpret_cast<void*>(offsetof(gfx::Vertex, normal)));
    glBindVertexArray(0);
    gfx::labelObject(GL_VERTEX_ARRAY, "L38.mergedVAO", vao);

    // =========================================================================
    // 物体数据：撒在一个远大于视锥的空间里，剔除才有意义
    // =========================================================================
    std::vector<ObjectData> objects(kMaxObjects);
    {
        std::mt19937 rng(20380);
        std::uniform_real_distribution<float> u(-1.0f, 1.0f);
        std::uniform_real_distribution<float> h(0.0f, 1.0f);
        for (int i = 0; i < kMaxObjects; ++i) {
            const glm::vec3 p(u(rng) * 120.0f, u(rng) * 40.0f, u(rng) * 120.0f);
            ObjectData& o = objects[static_cast<size_t>(i)];
            o.model = glm::translate(glm::mat4(1.0f), p);

            const float hue = h(rng);
            o.color = glm::vec4(0.5f + 0.5f * std::cos(6.2832f * hue),
                                0.5f + 0.5f * std::cos(6.2832f * (hue + 0.33f)),
                                0.5f + 0.5f * std::cos(6.2832f * (hue + 0.67f)), 1.0f);

            // 模型矩阵只含平移，所以世界球心就是平移量、半径就是网格半径。
            // 若模型带缩放，半径必须乘上最大缩放分量。
            o.bounds = glm::vec4(p, meshRadii[static_cast<size_t>(i) % meshRadii.size()]);
        }
    }

    GLuint objectSsbo = 0;
    glGenBuffers(1, &objectSsbo);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, objectSsbo);
    glBufferData(GL_SHADER_STORAGE_BUFFER,
                 static_cast<GLsizeiptr>(objects.size() * sizeof(ObjectData)),
                 objects.data(), GL_STATIC_DRAW);
    gfx::labelObject(GL_BUFFER, "L38.objectSSBO", objectSsbo);

    // 命令缓冲：既是 GL_DRAW_INDIRECT_BUFFER，也是计算着色器的 SSBO。
    GLuint cmdBuffer = 0;
    glGenBuffers(1, &cmdBuffer);
    glBindBuffer(GL_DRAW_INDIRECT_BUFFER, cmdBuffer);
    glBufferData(GL_DRAW_INDIRECT_BUFFER,
                 kMaxObjects * static_cast<GLsizeiptr>(sizeof(DrawElementsIndirectCommand)),
                 nullptr, GL_DYNAMIC_DRAW);
    gfx::labelObject(GL_BUFFER, "L38.commandBuffer", cmdBuffer);

    GLuint rangeSsbo = 0;
    glGenBuffers(1, &rangeSsbo);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, rangeSsbo);
    glBufferData(GL_SHADER_STORAGE_BUFFER,
                 static_cast<GLsizeiptr>(ranges.size() * sizeof(MeshRange)),
                 ranges.data(), GL_STATIC_DRAW);
    gfx::labelObject(GL_BUFFER, "L38.meshRanges", rangeSsbo);

    // =========================================================================
    // 计数缓冲：一个 uint，同时挂在两个目标上
    // =========================================================================
    // 作为 SSBO（binding 3）被计算着色器 atomicAdd 累加；
    // 作为 GL_PARAMETER_BUFFER 被 glMultiDrawElementsIndirectCount 读取。
    // 这一个缓冲就是「GPU 自己决定画多少」的全部秘密——数值从产生到消费
    // 都在显存里，CPU 连看一眼都不需要。
    GLuint countBuffer = 0;
    glGenBuffers(1, &countBuffer);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, countBuffer);
    glBufferData(GL_SHADER_STORAGE_BUFFER, sizeof(GLuint), nullptr, GL_DYNAMIC_COPY);
    gfx::labelObject(GL_BUFFER, "L38.drawCount", countBuffer);

    std::vector<DrawElementsIndirectCommand> cpuCommands(kMaxObjects);

    // =========================================================================
    // 相机与交互
    // =========================================================================
    gfx::Camera camera(glm::vec3(0.0f, 0.0f, 40.0f), glm::vec3(0.0f, 1.0f, 0.0f),
                      -90.0f, 0.0f);
    camera.setMovementSpeed(45.0f);

    int  mode        = 2;
    int  objectCount = 20000;
    bool freezeCull  = false;
    std::array<glm::vec4, 6> frozenPlanes{};

    window.setKeyCallback([&](int key, int, int action, int) {
        if (action != GLFW_PRESS) return;
        if (key == GLFW_KEY_ESCAPE) glfwSetWindowShouldClose(window.handle(), GLFW_TRUE);
        if (key >= GLFW_KEY_1 && key <= GLFW_KEY_4) {
            mode = key - GLFW_KEY_1;
            std::printf("[L38] 路径: %s\n", modeName(mode));
        }
        if (key == GLFW_KEY_F) {
            freezeCull = !freezeCull;
            std::printf("[L38] 剔除视锥%s。%s\n",
                        freezeCull ? "已冻结" : "已解冻",
                        freezeCull ? "现在拉远相机，可以从外部看到剔除留下的空洞。" : "");
        }
        if (key == GLFW_KEY_EQUAL || key == GLFW_KEY_KP_ADD) {
            objectCount = std::min(objectCount * 2, kMaxObjects);
            std::printf("[L38] 物体数: %d\n", objectCount);
        }
        if (key == GLFW_KEY_MINUS || key == GLFW_KEY_KP_SUBTRACT) {
            objectCount = std::max(objectCount / 2, 64);
            std::printf("[L38] 物体数: %d\n", objectCount);
        }
        if (key == GLFW_KEY_R) {
            shader.recompileFromDisk();
            culler.recompileFromDisk();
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

    double avgCpuMs   = 0.0;
    int    frame      = 0;
    int    visibleNow = 0;

    window.setFrameCallback([&](float dt) {
        gfx::Camera::Movement m = gfx::Camera::Movement::None;
        if (window.isKeyDown(GLFW_KEY_W)) m |= gfx::Camera::Movement::Forward;
        if (window.isKeyDown(GLFW_KEY_S)) m |= gfx::Camera::Movement::Back;
        if (window.isKeyDown(GLFW_KEY_A)) m |= gfx::Camera::Movement::Left;
        if (window.isKeyDown(GLFW_KEY_D)) m |= gfx::Camera::Movement::Right;
        camera.processKeyboard(m, dt);

        const glm::mat4 view = camera.viewMatrix();
        const glm::mat4 proj = camera.projectionMatrix(window.aspect());

        // 剔除用的视锥可以与渲染用的相机**解耦**——这正是 F 键的实现方式，
        // 也是阴影贴图剔除、多视图渲染等场景的通用做法。
        if (!freezeCull) frozenPlanes = extractFrustumPlanes(proj * view);
        const std::array<glm::vec4, 6>& cullPlanes = frozenPlanes;

        glViewport(0, 0, window.width(), window.height());
        glClearColor(0.03f, 0.04f, 0.06f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        const auto t0 = std::chrono::high_resolution_clock::now();

        GLsizei drawCount = 0;   // 提交给 MDI 的命令条数

        if (mode <= 1) {
            // ============ CPU 生成命令（不剔除 / CPU 剔除） ============
            gfx::pushDebugGroup(mode == 0 ? "L38.cpu_nocull" : "L38.cpu_cull");
            int written = 0;
            for (int i = 0; i < objectCount; ++i) {
                if (mode == 1 &&
                    !sphereInFrustum(cullPlanes, objects[static_cast<size_t>(i)].bounds)) {
                    continue;
                }
                const MeshRange& r = ranges[static_cast<size_t>(i) % ranges.size()];
                // baseInstance 存物体索引，供 culled.vert 的 gl_BaseInstance 取用。
                cpuCommands[static_cast<size_t>(written++)] = {
                    r.indexCount, 1u, r.firstIndex, r.baseVertex, static_cast<GLuint>(i)};
            }
            glBindBuffer(GL_DRAW_INDIRECT_BUFFER, cmdBuffer);
            glBufferSubData(
                GL_DRAW_INDIRECT_BUFFER, 0,
                static_cast<GLsizeiptr>(written * sizeof(DrawElementsIndirectCommand)),
                cpuCommands.data());
            drawCount  = written;
            visibleNow = written;
            gfx::popDebugGroup();
        } else {
            // ============ GPU 生成命令（压缩 / 打洞） ============
            const bool compact = (mode == 2);

            gfx::pushDebugGroup("L38.gpu_cull");

            // 计数缓冲每帧清零。用 GPU 端清零而不是从 CPU 传一个 0 过去，
            // 避免一次没必要的主机→设备传输（见 L35）。
            const GLuint zero = 0;
            glBindBuffer(GL_SHADER_STORAGE_BUFFER, countBuffer);
            glClearBufferSubData(GL_SHADER_STORAGE_BUFFER, GL_R32UI, 0, sizeof(GLuint),
                                 GL_RED_INTEGER, GL_UNSIGNED_INT, &zero);
            glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);

            culler.use();
            culler.setUint("uObjectCount", static_cast<unsigned>(objectCount));
            culler.setUint("uMeshCount", static_cast<unsigned>(ranges.size()));
            culler.setBool("uCompact", compact);
            // uniform 数组要逐元素按名设置：GLSL 里 uFrustumPlanes[k] 各自
            // 有独立的 location，不能只设 uFrustumPlanes 就指望覆盖全部。
            for (int p = 0; p < 6; ++p) {
                char nameBuf[32];
                std::snprintf(nameBuf, sizeof(nameBuf), "uFrustumPlanes[%d]", p);
                culler.setVec4(nameBuf, cullPlanes[static_cast<size_t>(p)]);
            }

            glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, objectSsbo);
            glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, cmdBuffer);
            glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, rangeSsbo);
            glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, countBuffer);

            culler.dispatch(static_cast<GLuint>((objectCount + kLocalSize - 1) / kLocalSize),
                            1, 1);

            // GL_COMMAND_BARRIER_BIT 同时覆盖两件事：命令缓冲将被当作间接
            // 命令读取，以及**参数缓冲将被当作 drawcount 读取**。压缩模式
            // 依赖后者，少了这个屏障会读到上一帧甚至未初始化的数量。
            glMemoryBarrier(GL_COMMAND_BARRIER_BIT | GL_SHADER_STORAGE_BARRIER_BIT);
            gfx::popDebugGroup();

            // 打洞模式命令槽位固定，仍要提交 N 条（GPU 跳过 instanceCount==0）。
            drawCount = compact ? 0 : objectCount;
        }

        shader.use();
        shader.setMat4("uView", view);
        shader.setMat4("uProjection", proj);
        shader.setVec3("uCamPos", camera.position());
        shader.setVec3("uLightDir", glm::normalize(glm::vec3(-0.35f, -1.0f, -0.4f)));

        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, objectSsbo);
        glBindVertexArray(vao);
        glBindBuffer(GL_DRAW_INDIRECT_BUFFER, cmdBuffer);

        if (mode == 2) {
            // ============ 绘制数量也来自显存 ============
            // glMultiDrawElementsIndirectCount 从 GL_PARAMETER_BUFFER 的
            // 指定字节偏移处读一个 uint 作为实际命令条数，上限由
            // maxdrawcount 兜住（防止 GPU 写出的数值越界）。
            // 这是 GL 4.6 的核心特性（原 GL_ARB_indirect_parameters）。
            gfx::pushDebugGroup("L38.mdi_count");
            glBindBuffer(GL_PARAMETER_BUFFER, countBuffer);
            glMultiDrawElementsIndirectCount(GL_TRIANGLES, GL_UNSIGNED_INT,
                                             nullptr,      // 命令缓冲偏移
                                             0,            // 参数缓冲中 drawcount 的字节偏移
                                             objectCount,  // maxdrawcount：安全上限
                                             0);           // stride 0 = 紧密排列
            gfx::popDebugGroup();
        } else {
            gfx::pushDebugGroup("L38.mdi");
            glMultiDrawElementsIndirect(GL_TRIANGLES, GL_UNSIGNED_INT, nullptr,
                                        drawCount, 0);
            gfx::popDebugGroup();
        }

        const auto t1 = std::chrono::high_resolution_clock::now();
        const double cpuMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
        avgCpuMs = (frame == 0) ? cpuMs : avgCpuMs * 0.95 + cpuMs * 0.05;

        glBindVertexArray(0);

        // 低频回读可见数量，仅为了显示。回读会强制 CPU 等 GPU（见 L35），
        // 所以每 30 帧才做一次——**真实渲染器里根本不需要这个回读**，
        // 这正是 GPU 驱动剔除的意义：数量只有 GPU 需要知道。
        if (mode == 2 && frame % 30 == 0) {
            GLuint n = 0;
            glBindBuffer(GL_SHADER_STORAGE_BUFFER, countBuffer);
            glGetBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, sizeof(GLuint), &n);
            visibleNow = static_cast<int>(n);
        }

        if (++frame % 60 == 0) {
            char title[256];
            std::snprintf(title, sizeof(title),
                          "L38 — GPU 驱动剔除 | %s%s | %d 物体 | 可见 %s | CPU %.3f ms | %.1f FPS",
                          modeName(mode), freezeCull ? " [视锥已冻结]" : "",
                          objectCount,
                          mode == 3 ? "N/A(打洞)" : std::to_string(visibleNow).c_str(),
                          avgCpuMs, dt > 0.0f ? 1.0f / dt : 0.0f);
            glfwSetWindowTitle(window.handle(), title);
        }
    });

    std::printf("[L38] 先按 1/2/3 对比 CPU 提交耗时：路径 3 的耗时与物体数几乎无关。\n");
    std::printf("[L38] 再按 F 冻结视锥并拉远相机，观察剔除留下的空洞形状是否与视锥吻合。\n");
    window.run();

    glDeleteVertexArrays(1, &vao);
    glDeleteBuffers(1, &vbo);
    glDeleteBuffers(1, &ebo);
    glDeleteBuffers(1, &objectSsbo);
    glDeleteBuffers(1, &cmdBuffer);
    glDeleteBuffers(1, &rangeSsbo);
    glDeleteBuffers(1, &countBuffer);
    return 0;
}
