// =============================================================================
// 第 22 课 — 几何着色器（Geometry Shader）：法线可视化与爆炸效果
// =============================================================================
//
// 学习目标：
//   * 理解几何着色器在管线中的位置和它独有的能力：
//     一次处理**一个完整图元**，可以修改它、丢弃它、复制它，
//     甚至**改变图元类型**（三角形进 → 线段出）。
//   * 用 GS 做法线可视化 —— 这是调试模型法线/绕行方向最有效的工具。
//   * 用 GS 做爆炸效果 —— 理解「按图元」而非「按顶点」变换的含义。
//   * 亲手感受 GS 的性能代价：即使只是原样透传，它也不是免费的。
//
// 管线全貌（本课新增的一环用 ★ 标出）：
//   顶点着色器 → ★几何着色器 → 图元装配/裁剪 → 光栅化 → 片元着色器
//
// GS 的三个必备声明：
//   layout (triangles) in;                          输入图元类型
//   layout (triangle_strip, max_vertices = 3) out;  输出图元类型 + 上限
//   in VS_OUT { ... } gs_in[];                      输入是**数组**
// 前两条决定驱动如何分配输出缓冲，第三条体现了「一次拿到整个图元」。
//
// 常见陷阱：
//   1. 忘了 EndPrimitive()。输出 line_strip 时若不逐段收尾，
//      所有线段会首尾相连成一条乱七八糟的折线。
//   2. max_vertices 写小了。超出的顶点被**静默丢弃**，
//      表现为图元莫名缺失，且不会报任何错误 —— 极难排查。
//   3. 顶点着色器插了 GS 之后就不该再写 gl_Position
//      （写了也会被 GS 的输出覆盖，属于误导性代码）。
//   4. 输入布局与 glDrawElements 的图元模式必须匹配：
//      GS 声明 `layout (triangles) in` 时用 GL_LINES 绘制会直接报错。
//      本课的法线可视化 pass 依然用 GL_TRIANGLES 绘制 ——
//      「线」是 GS 造出来的，不是画出来的。
//   5. 以为 GS 能替代实例化来生成大量几何。恰恰相反：GS 破坏了
//      顶点处理的完全并行性，吞吐往往比实例化差一个数量级。
//      需要海量副本时请看下一课（L23 实例化）。
//
// 操作方式：
//   1           — 法线可视化：关 / 顶点法线 / 面法线 / 两者
//   2           — 爆炸动画开关（关闭后可用 +/- 手动控制）
//   3           — 主体绘制路径：几何着色器 / 直连顶点着色器（对比开销）
//   4           — 切换观察对象：球 / 立方体 / 圆环
//   +/-         — 手动调整爆炸幅度 / 法线刺长度（按住 Ctrl 调刺长）
//   WASD+鼠标   — 移动视角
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

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

namespace {

std::string findAssetsRoot() {
    namespace fs = std::filesystem;
    fs::path dir = fs::current_path();
    for (int i = 0; i < 6; ++i) {
        const fs::path candidate = dir / "assets";
        if (fs::exists(candidate) && fs::is_directory(candidate)) {
            return candidate.string();
        }
        if (!dir.has_parent_path()) break;
        dir = dir.parent_path();
    }
    std::fprintf(stderr, "[L22] 找不到 assets 目录（当前目录: %s）\n",
                 fs::current_path().string().c_str());
    return "assets";
}

const char* normalModeName(int m) {
    switch (m) {
        case 1:  return "顶点法线（青，光照实际使用的法线）";
        case 2:  return "面法线（黄，揭示三角形绕行方向）";
        case 3:  return "顶点法线 + 面法线";
        default: return "关";
    }
}

const char* shapeName(int s) {
    switch (s) {
        case 1:  return "立方体（面法线分组明显，爆炸后散成 6 片）";
        case 2:  return "圆环（法线变化连续，爆炸像撕开的橡皮圈）";
        default: return "球体（经纬细分，顶点法线均匀发散）";
    }
}

}  // namespace

int main() {
    gfx::Window window({"L22 — 几何着色器（法线可视化与爆炸）", 1280, 720});
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    const std::string assets = findAssetsRoot();

    // 三个 program，共享同一份网格数据：
    //   explodeShader —— VS → GS(爆炸) → lit.frag
    //   normalShader  —— VS → GS(生成线段) → normal_lines.frag
    //   plainShader   —— VS → lit.frag（不经过 GS，用于对比开销）
    gfx::Shader explodeShader(assets + "/shaders/gs_pass.vert",
                             assets + "/shaders/lit.frag",
                             assets + "/shaders/explode.geom");
    gfx::Shader normalShader(assets + "/shaders/gs_pass.vert",
                            assets + "/shaders/normal_lines.frag",
                            assets + "/shaders/normal_lines.geom");
    gfx::Shader plainShader(assets + "/shaders/lit.vert",
                           assets + "/shaders/lit.frag");
    if (!explodeShader.valid() || !normalShader.valid() || !plainShader.valid()) {
        return 1;
    }

    gfx::Mesh sphere(gfx::geometry::sphere(1.0f, 48, 24), "L22.sphere");
    gfx::Mesh cube(gfx::geometry::cube(1.4f), "L22.cube");
    gfx::Mesh torus(gfx::geometry::torus(0.8f, 0.32f, 64, 32), "L22.torus");

    auto applyStaticUniforms = [&] {
        // lit.frag 在本课统一走「纯色」分支：注意力应放在几何变化上，
        // 贴图反而会干扰对法线方向的观察。
        explodeShader.use();
        explodeShader.setBool("uHasTexture", false);
        explodeShader.setVec3("uColor", glm::vec3(0.72f, 0.55f, 0.32f));
        plainShader.use();
        plainShader.setBool("uHasTexture", false);
        plainShader.setVec3("uColor", glm::vec3(0.72f, 0.55f, 0.32f));
        plainShader.setFloat("uUVScale", 1.0f);
    };
    applyStaticUniforms();

    gfx::Camera camera(glm::vec3(0.0f, 0.6f, 4.2f), glm::vec3(0.0f, 1.0f, 0.0f),
                      -90.0f, -6.0f);
    camera.setMovementSpeed(3.5f);

    // --- 本课的开关 ---------------------------------------------------------
    int   normalMode   = 1;      // 1（默认开着顶点法线，这是 GS 最实用的用途）
    bool  animate      = true;   // 2
    bool  useGeometry  = true;   // 3
    int   shape        = 0;      // 4
    float magnitude    = 0.0f;   // +/-（爆炸幅度）
    float normalLength = 0.18f;  // Ctrl + +/-（刺长）

    window.setKeyCallback([&](int key, int, int action, int mods) {
        if (action != GLFW_PRESS) return;
        if (key == GLFW_KEY_ESCAPE) glfwSetWindowShouldClose(window.handle(), GLFW_TRUE);
        if (key == GLFW_KEY_1) {
            normalMode = (normalMode + 1) % 4;
            std::printf("[L22] 法线可视化: %s\n", normalModeName(normalMode));
        }
        if (key == GLFW_KEY_2) {
            animate = !animate;
            std::printf("[L22] 爆炸动画: %s（关闭时用 +/- 手动调幅度）\n",
                        animate ? "开" : "关");
        }
        if (key == GLFW_KEY_3) {
            useGeometry = !useGeometry;
            std::printf("[L22] 主体绘制路径: %s\n",
                        useGeometry ? "顶点 → 几何 → 片元（可爆炸，但 GS 有固定开销）"
                                    : "顶点 → 片元（无 GS，爆炸失效，吞吐更高）");
        }
        if (key == GLFW_KEY_4) {
            shape = (shape + 1) % 3;
            std::printf("[L22] 观察对象: %s\n", shapeName(shape));
        }

        const bool ctrl = (mods & GLFW_MOD_CONTROL) != 0;
        if (key == GLFW_KEY_EQUAL || key == GLFW_KEY_KP_ADD) {
            if (ctrl) {
                normalLength = glm::min(normalLength + 0.03f, 1.0f);
                std::printf("[L22] 法线刺长 = %.2f\n", normalLength);
            } else {
                animate = false;
                magnitude = glm::min(magnitude + 0.05f, 2.0f);
                std::printf("[L22] 爆炸幅度 = %.2f\n", magnitude);
            }
        }
        if (key == GLFW_KEY_MINUS || key == GLFW_KEY_KP_SUBTRACT) {
            if (ctrl) {
                normalLength = glm::max(normalLength - 0.03f, 0.02f);
                std::printf("[L22] 法线刺长 = %.2f\n", normalLength);
            } else {
                animate = false;
                magnitude = glm::max(magnitude - 0.05f, 0.0f);
                std::printf("[L22] 爆炸幅度 = %.2f\n", magnitude);
            }
        }
        if (key == GLFW_KEY_R) {
            const bool a = explodeShader.tryHotReload();
            const bool b = normalShader.tryHotReload();
            const bool c = plainShader.tryHotReload();
            if (a || b || c) applyStaticUniforms();
            std::printf("[L22] 热重载: explode=%s normals=%s plain=%s\n",
                        a ? "ok" : "-", b ? "ok" : "-", c ? "ok" : "-");
        }
    });

    double lastX = window.width() / 2.0, lastY = window.height() / 2.0;
    bool firstMouse = true;
    window.setMouseMoveCallback([&](double x, double y) {
        if (firstMouse) { lastX = x; lastY = y; firstMouse = false; return; }
        camera.processMouse(static_cast<float>(x - lastX),
                            static_cast<float>(lastY - y));
        lastX = x; lastY = y;
    });
    window.setScrollCallback([&](double, double yo) {
        camera.processScroll(static_cast<float>(yo));
    });

    const glm::vec3 lightDir = glm::normalize(glm::vec3(-0.4f, -0.8f, -0.5f));

    window.setFrameCallback([&](float dt) {
        gfx::Camera::Movement m = gfx::Camera::Movement::None;
        if (window.isKeyDown(GLFW_KEY_W)) m |= gfx::Camera::Movement::Forward;
        if (window.isKeyDown(GLFW_KEY_S)) m |= gfx::Camera::Movement::Back;
        if (window.isKeyDown(GLFW_KEY_A)) m |= gfx::Camera::Movement::Left;
        if (window.isKeyDown(GLFW_KEY_D)) m |= gfx::Camera::Movement::Right;
        if (window.isKeyDown(GLFW_KEY_SPACE))      m |= gfx::Camera::Movement::Up;
        if (window.isKeyDown(GLFW_KEY_LEFT_SHIFT)) m |= gfx::Camera::Movement::Down;
        camera.processKeyboard(m, dt);

        glClearColor(0.05f, 0.06f, 0.09f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        // 爆炸后碎片的背面会露出来，剔除会让它看起来「破洞」，故关闭。
        glDisable(GL_CULL_FACE);

        const glm::mat4 view = camera.viewMatrix();
        const glm::mat4 proj = camera.projectionMatrix(window.aspect());
        const float t = static_cast<float>(glfwGetTime());

        if (animate) {
            // 用 |sin| 让幅度在 0 和峰值之间往复：0 处能看到完整模型，
            // 峰值处碎片散开 —— 一个动画里同时呈现两端的状态。
            magnitude = std::fabs(std::sin(t * 0.7f)) * 0.9f;
        }

        glm::mat4 model = glm::rotate(glm::mat4(1.0f), t * 0.3f,
                                      glm::vec3(0.25f, 1.0f, 0.15f));
        const gfx::Mesh& mesh = (shape == 1) ? cube : (shape == 2) ? torus : sphere;

        // --- Pass 1：主体 ----------------------------------------------------
        if (useGeometry) {
            gfx::pushDebugGroup("L22.explode");
            explodeShader.use();
            explodeShader.setMat4("uModel", model);
            explodeShader.setMat4("uView", view);
            explodeShader.setMat4("uProjection", proj);
            explodeShader.setFloat("uMagnitude", magnitude);
            explodeShader.setVec3("uLightDir", lightDir);
            explodeShader.setVec3("uViewPos", camera.position());
            mesh.draw();
            gfx::popDebugGroup();
        } else {
            // 同样的网格、同样的片元着色器，只是少了 GS 这一环。
            // 视觉上除了不能爆炸没有区别 —— 这正是要对比的点：
            // GS 的开销来自管线结构本身，而不是它做了多少事。
            gfx::pushDebugGroup("L22.plain");
            plainShader.use();
            plainShader.setMat4("uModel", model);
            plainShader.setMat4("uView", view);
            plainShader.setMat4("uProjection", proj);
            plainShader.setFloat("uUVScale", 1.0f);
            plainShader.setVec3("uLightDir", lightDir);
            plainShader.setVec3("uViewPos", camera.position());
            mesh.draw();
            gfx::popDebugGroup();
        }

        // --- Pass 2：法线线段 -------------------------------------------------
        // 注意这里**仍然用 GL_TRIANGLES 绘制同一个网格**（mesh.draw()）：
        // 线段完全由几何着色器凭空造出，CPU 侧没有任何额外的顶点数据。
        // 这就是 GS 用作调试工具时最大的好处 —— 零数据准备成本。
        if (normalMode != 0) {
            gfx::pushDebugGroup("L22.normal_lines");
            normalShader.use();
            normalShader.setMat4("uModel", model);
            normalShader.setMat4("uView", view);
            normalShader.setMat4("uProjection", proj);
            normalShader.setFloat("uLength", normalLength);
            normalShader.setBool("uShowVertexNormals", normalMode == 1 || normalMode == 3);
            normalShader.setBool("uShowFaceNormals",   normalMode == 2 || normalMode == 3);
            mesh.draw();
            gfx::popDebugGroup();
        }
    });

    std::printf("[L22] 法线可视化: %s | 观察对象: %s\n",
                normalModeName(normalMode), shapeName(shape));
    std::printf("[L22] 提示：先按 2 关掉动画，再按 1 循环法线模式，"
                "能最清楚地看出顶点法线与面法线的区别。\n");

    window.run();
    return 0;
}
