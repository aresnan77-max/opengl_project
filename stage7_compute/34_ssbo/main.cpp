// =============================================================================
// 第 34 课 — SSBO（着色器存储缓冲对象）：GPU 端的可读写大数组
// =============================================================================
//
// 学习目标：
//   * 理解 SSBO 与 UBO 的分工：
//       UBO  —— 只读、小（典型上限 64KB）、大小编译期固定，适合矩阵/材质参数
//       SSBO —— 可读**可写**、大（显存级）、末尾成员可变长，适合大批数据
//   * 掌握 std430 与 std140 的布局差异，这是 SSBO 最高发的 bug 来源。
//   * 建立「数据常驻显存」的思维：粒子的位置速度从初始化之后就再也不回 CPU，
//     计算着色器改完，顶点着色器直接读同一块显存来画。
//   * 理解顶点着色器**直接索引 SSBO**（gl_VertexID）这条路径：整个绘制
//     没有 VBO、没有顶点属性、没有 VAO 属性配置。
//
// 本课的数据流（一次都不经过 CPU）：
//   [初始化] CPU 生成 N 个粒子 → glBufferData 上传一次
//        ↓
//   [每帧]  计算着色器读改写 SSBO（binding 0）
//        ↓  glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT)
//           顶点着色器用 gl_VertexID 从**同一个** SSBO 读位置 → 画点精灵
//
// 布局陷阱详解（务必理解）：
//   std140 中 vec3 占 16 字节（按 vec4 对齐并填充），数组元素还会被向上
//   补齐到 16 字节的倍数。于是 C++ 里紧凑的 `struct { vec3 p; vec3 v; }`
//   （24 字节）与 GLSL 的 std140 视图（32 字节）错位，第 2 个粒子起全乱，
//   表现为粒子乱飞或聚成诡异的条带。
//   本课的双重保险：① 用 std430；② C++ 与 GLSL 两侧都用 vec4 承载 vec3
//   数据，并用 static_assert 把结构体大小钉死在 32 字节。
//
// 操作方式：
//   1/2/3       — 力场模式：引力吸引 / 漩涡 / 重力+地面反弹
//   +/-         — 增减吸引力强度
//   空格        — 重置粒子（重新上传初始状态）
//   鼠标 + WASD  — 移动视角，滚轮缩放
//   R           — 热重载计算着色器
//   ESC         — 退出
// =============================================================================

#include "Camera.h"
#include "Debug.h"
#include "Shader.h"
#include "Window.h"

#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

namespace {

// 粒子数。SSBO 的容量优势在这里体现：1M 个粒子 × 32 字节 = 32MB，
// 对 UBO 的 64KB 上限来说完全不可能，对 SSBO 只是小意思。
constexpr int kParticleCount = 1 << 20;   // 1,048,576

// 必须与 particle_update.comp 的 local_size_x 一致。
constexpr int kLocalSize = 256;

/// 与 GLSL 端 `struct Particle` 严格对应的 CPU 结构体。
///
/// 刻意用 vec4 而不是 vec3：即便在 std430 下 vec3 的对齐规则也是 16 字节
/// （只有数组元素的补齐规则放宽了），用 vec4 能让两侧布局一目了然，
/// 不必在脑子里推演对齐规则。w 分量顺便存了有用的数据（生命值），
/// 所以这不算浪费。
struct Particle {
    glm::vec4 position;   // xyz = 位置，w = 1
    glm::vec4 velocity;   // xyz = 速度，w = 生命值
};

// 布局假设写成编译期断言：一旦有人把 vec4 改回 vec3，这里立刻编译失败，
// 而不是留到运行时表现为诡异的画面。
static_assert(sizeof(Particle) == 32, "Particle 必须是 32 字节以匹配 std430 布局");

std::string findAssetsRoot() {
    namespace fs = std::filesystem;
    fs::path dir = fs::current_path();
    for (int i = 0; i < 6; ++i) {
        const fs::path candidate = dir / "assets";
        if (fs::exists(candidate) && fs::is_directory(candidate)) return candidate.string();
        if (!dir.has_parent_path()) break;
        dir = dir.parent_path();
    }
    std::fprintf(stderr, "[L34] 找不到 assets 目录\n");
    return "assets";
}

/// 生成初始粒子：在一个盒子里均匀散布，速度为零。
std::vector<Particle> makeParticles() {
    std::mt19937 rng(1234);
    std::uniform_real_distribution<float> box(-1.0f, 1.0f);
    std::uniform_real_distribution<float> life(0.2f, 1.0f);

    std::vector<Particle> out(kParticleCount);
    for (auto& p : out) {
        p.position = glm::vec4(box(rng) * 6.0f, box(rng) * 4.0f, box(rng) * 6.0f, 1.0f);
        p.velocity = glm::vec4(0.0f, 0.0f, 0.0f, life(rng));
    }
    return out;
}

}  // namespace

int main() {
    gfx::Window window({"L34 — SSBO：百万粒子 GPU 模拟", 1280, 720});
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    const std::string assets = findAssetsRoot();
    const std::string sh = assets + "/shaders/";

    gfx::Shader update = gfx::Shader::computeFromFile(sh + "particle_update.comp");
    gfx::Shader render(sh + "particle_render.vert", sh + "particle_render.frag");
    if (!update.valid() || !render.valid()) return 1;

    // --- 打印 SSBO 相关上限，与 UBO 对比 ---------------------------------
    GLint maxSsbo = 0, maxUbo = 0, maxSsboBindings = 0;
    glGetIntegerv(GL_MAX_SHADER_STORAGE_BLOCK_SIZE, &maxSsbo);
    glGetIntegerv(GL_MAX_UNIFORM_BLOCK_SIZE, &maxUbo);
    glGetIntegerv(GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS, &maxSsboBindings);
    std::printf("[L34] SSBO 单块上限 : %d 字节 (%.1f MB)\n",
                maxSsbo, static_cast<double>(maxSsbo) / (1024.0 * 1024.0));
    std::printf("[L34] UBO  单块上限 : %d 字节 (%.1f KB)  <- 差距就是选型理由\n",
                maxUbo, static_cast<double>(maxUbo) / 1024.0);
    std::printf("[L34] SSBO 绑定点数 : %d\n", maxSsboBindings);

    // --- 创建并上传 SSBO --------------------------------------------------
    const std::vector<Particle> initial = makeParticles();
    const GLsizeiptr bufferBytes =
        static_cast<GLsizeiptr>(initial.size() * sizeof(Particle));

    GLuint ssbo = 0;
    glGenBuffers(1, &ssbo);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, ssbo);
    // GL_DYNAMIC_COPY：GPU 频繁读写、CPU 基本不碰——正是本课的访问模式。
    glBufferData(GL_SHADER_STORAGE_BUFFER, bufferBytes, initial.data(), GL_DYNAMIC_COPY);
    gfx::labelObject(GL_BUFFER, "L34.particleSSBO", ssbo);
    std::printf("[L34] 已上传 %d 个粒子，共 %.1f MB 常驻显存。\n",
                kParticleCount, static_cast<double>(bufferBytes) / (1024.0 * 1024.0));

    // 核心线索：把缓冲绑到 binding 0，计算着色器与顶点着色器都声明
    // `layout(std430, binding = 0)`，于是两者操作的是同一块显存。
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, ssbo);

    // 绘制点时仍然需要一个 VAO（核心 profile 的硬性要求），但它是**空的**：
    // 不配置任何顶点属性，数据全靠着色器里的 gl_VertexID 索引 SSBO。
    GLuint emptyVao = 0;
    glGenVertexArrays(1, &emptyVao);
    gfx::labelObject(GL_VERTEX_ARRAY, "L34.emptyVAO", emptyVao);

    // --- 相机与交互 -------------------------------------------------------
    gfx::Camera camera(glm::vec3(0.0f, 0.0f, 16.0f), glm::vec3(0.0f, 1.0f, 0.0f),
                      -90.0f, 0.0f);
    camera.setMovementSpeed(8.0f);

    int   mode     = 0;
    float strength = 12.0f;

    window.setKeyCallback([&](int key, int, int action, int) {
        if (action != GLFW_PRESS) return;
        if (key == GLFW_KEY_ESCAPE) glfwSetWindowShouldClose(window.handle(), GLFW_TRUE);
        if (key == GLFW_KEY_1) { mode = 0; std::printf("[L34] 力场: 引力吸引\n"); }
        if (key == GLFW_KEY_2) { mode = 1; std::printf("[L34] 力场: 漩涡\n"); }
        if (key == GLFW_KEY_3) { mode = 2; std::printf("[L34] 力场: 重力 + 地面反弹\n"); }
        if (key == GLFW_KEY_EQUAL || key == GLFW_KEY_KP_ADD) {
            strength = std::min(strength + 4.0f, 80.0f);
            std::printf("[L34] 吸引力强度: %.1f\n", strength);
        }
        if (key == GLFW_KEY_MINUS || key == GLFW_KEY_KP_SUBTRACT) {
            strength = std::max(strength - 4.0f, 0.0f);
            std::printf("[L34] 吸引力强度: %.1f\n", strength);
        }
        if (key == GLFW_KEY_SPACE) {
            // 重置：把初始数据重新灌回 SSBO。注意这是本课唯一一次
            // CPU→GPU 的数据传输（除了启动时那次）。
            glBindBuffer(GL_SHADER_STORAGE_BUFFER, ssbo);
            glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, bufferBytes, initial.data());
            std::printf("[L34] 已重置粒子。\n");
        }
        if (key == GLFW_KEY_R) std::printf("[L34] 热重载: %s\n", update.tryHotReload() ? "ok" : "-");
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

    // 粒子用加法混合叠出发光感，并关掉深度写入（点云本身不需要遮挡关系）。
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glEnable(GL_PROGRAM_POINT_SIZE);   // 允许着色器写 gl_PointSize
    glDisable(GL_DEPTH_TEST);

    window.setFrameCallback([&](float dt) {
        gfx::Camera::Movement m = gfx::Camera::Movement::None;
        if (window.isKeyDown(GLFW_KEY_W)) m |= gfx::Camera::Movement::Forward;
        if (window.isKeyDown(GLFW_KEY_S)) m |= gfx::Camera::Movement::Back;
        if (window.isKeyDown(GLFW_KEY_A)) m |= gfx::Camera::Movement::Left;
        if (window.isKeyDown(GLFW_KEY_D)) m |= gfx::Camera::Movement::Right;
        camera.processKeyboard(m, dt);

        const float t = static_cast<float>(glfwGetTime());
        // 吸引点绕一圈慢慢移动，让粒子群持续被搅动。
        const glm::vec3 attractor(std::sin(t * 0.4f) * 4.0f,
                                  std::sin(t * 0.27f) * 2.0f,
                                  std::cos(t * 0.4f) * 4.0f);

        // ============ 模拟 pass：计算着色器读改写 SSBO ============
        gfx::pushDebugGroup("L34.simulate");
        update.use();
        // dt 做个上限保护：某帧卡顿导致 dt 过大时，显式积分会炸开。
        update.setFloat("uDt", std::min(dt, 0.033f));
        update.setFloat("uTime", t);
        update.setVec3("uAttractor", attractor);
        update.setFloat("uAttractStrength", strength);
        update.setInt("uMode", mode);
        update.dispatch((kParticleCount + kLocalSize - 1) / kLocalSize, 1, 1);
        gfx::popDebugGroup();

        // ============ 屏障：SSBO 的写入要对顶点着色器的读取可见 ============
        // 注意屏障位与 L33 不同：那里写的是 image（IMAGE_ACCESS），
        // 这里写的是 SSBO（SHADER_STORAGE）。用错位等于没插屏障。
        glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);

        // ============ 渲染 pass：顶点着色器直接读同一个 SSBO ============
        gfx::pushDebugGroup("L34.render");
        glViewport(0, 0, window.width(), window.height());
        glClearColor(0.02f, 0.02f, 0.04f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);

        render.use();
        render.setMat4("uView", camera.viewMatrix());
        render.setMat4("uProjection", camera.projectionMatrix(window.aspect()));
        render.setFloat("uPointSize", 12.0f);

        // 绑空 VAO，直接画 N 个点——没有任何顶点属性参与。
        glBindVertexArray(emptyVao);
        glDrawArrays(GL_POINTS, 0, kParticleCount);
        glBindVertexArray(0);
        gfx::popDebugGroup();
    });

    std::printf("[L34] 100 万粒子的位置速度全程留在显存，CPU 每帧只发 2 个命令。\n");
    std::printf("[L34] 按 1/2/3 换力场，+/- 调强度，空格重置。\n");
    window.run();

    glDeleteBuffers(1, &ssbo);
    glDeleteVertexArrays(1, &emptyVao);
    return 0;
}
