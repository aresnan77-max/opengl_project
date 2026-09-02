// =============================================================================
// 第 25 课 — 视差贴图（Parallax Mapping）：让平面真的「凹」下去
// =============================================================================
//
// 学习目标：
//   * 看清法线贴图的极限在哪：为什么贴近了斜看就变回一张贴纸。
//   * 掌握视差偏移的核心公式，理解为什么必须在切线空间里算。
//   * 逐级对比三种实现：简单视差 → 陡峭视差 → POM，看清每一级修了什么。
//   * 理解视差自阴影 —— 法线贴图完全做不到的那一笔。
//   * 明白视差贴图仍然做不到什么（轮廓、深度缓冲），以及代价在哪。
//
// 一句话原理：
//   法线贴图改的是「这个像素的法线朝哪」；
//   视差贴图改的是「这个像素该去采样哪个 UV」。
//   既然视线是斜的，眼睛看到的其实不是脚下这一点，而是视线钻进高度场后
//   真正撞上的那一点 —— 把 UV 挪到那里，遮挡关系就对了。
//
// 三级演进各自解决的问题：
//   简单视差   一次采样，假设「脚下的深度代表整条视线」。陡峭处剧烈扭曲。
//   陡峭视差   沿视线分层步进求交。正确了，但层数有限 → 阶梯状分层。
//   POM        在跨越交点的那一步内线性插值。阶梯消失，成本几乎不增。
//
// 观察方法（这一课非常依赖正确的观察姿势）：
//   ★ 一定要**贴近墙面、把视角压低到掠射角**再按 1 循环模式。
//     正视时三种模式差别很小；掠射角下差距是断崖式的。
//   ★ 按 4 打开 UV 偏移调试视图，能直接看到偏移量随视角暴涨。
//   ★ 按 2 打开自阴影，砖缝才会真正「有深度」。
//
// 常见陷阱：
//   1. 高度图 / 深度图搞反。本项目 height.png 是高度图（砖面高、灰缝低），
//      着色器里统一做 depth = 1 - height。忘了取反 → 凹凸整体反向。
//   2. heightScale 调太大 → 求交失败，出现拖影和「熔化」。默认 0.06。
//   3. 偏移后的 UV 越界 → 边缘错位。按 3 可切换 discard 处理。
//   4. 忘了让法线也用偏移后的 UV 采样 → 光照与几何错位。
//   5. 期待轮廓也跟着起伏。做不到：视差不写深度、不改几何，
//      模型边缘永远是平的。要修轮廓得上 Displacement / Tessellation。
//
// 操作方式：
//   1           — 模式：关闭（纯法线贴图）/ 简单视差 / 陡峭视差 / POM
//   2           — 视差自阴影开关
//   3           — 越界 UV 丢弃开关
//   4           — UV 偏移调试视图
//   5           — 光源绕行动画开关
//   +/-         — 高度缩放（凹陷深度）
//   WASD+空格/Shift+鼠标 — 移动视角（务必贴近墙面掠射观察）
//   R           — 热重载着色器
//   ESC         — 退出
// =============================================================================

#include "Camera.h"
#include "Debug.h"
#include "Geometry.h"
#include "Mesh.h"
#include "Shader.h"
#include "Texture.h"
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
    std::fprintf(stderr, "[L25] 找不到 assets 目录（当前目录: %s）\n",
                 fs::current_path().string().c_str());
    return "assets";
}

const char* modeName(int m) {
    switch (m) {
        case 1:  return "简单视差（一次采样，陡峭处扭曲）";
        case 2:  return "陡峭视差（分层求交，有阶梯感）";
        case 3:  return "POM 视差遮挡（分层 + 插值，最平滑）";
        default: return "关闭（等价于 L24 的纯法线贴图）";
    }
}

}  // namespace

int main() {
    gfx::Window window({"L25 — 视差贴图（简单 / 陡峭 / POM）", 1280, 720});
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    const std::string assets = findAssetsRoot();

    gfx::Shader shader(assets + "/shaders/parallax.vert",
                      assets + "/shaders/parallax.frag");
    gfx::Shader lampShader(assets + "/shaders/flat.vert",
                          assets + "/shaders/flat.frag");
    if (!shader.valid() || !lampShader.valid()) return 1;

    // 数据贴图一律 srgb=false。
    gfx::TexturePtr normalTex =
        gfx::Texture::loadFromFile(assets + "/textures/texgen/normal.png", false);
    gfx::TexturePtr heightTex =
        gfx::Texture::loadFromFile(assets + "/textures/texgen/height.png", false);
    if (!normalTex || !heightTex) return 1;

    // 只用一面墙：视差贴图的效果全靠「贴近 + 掠射」观察，
    // 场景里放太多东西反而分散注意力。
    gfx::Mesh wall(gfx::geometry::quad(1.0f), "L25.wall");
    gfx::Mesh lamp(gfx::geometry::sphere(0.05f, 16, 8), "L25.lamp");

    // 初始相机故意压低、靠近墙面，一开机就处在能看出差别的位置。
    gfx::Camera camera(glm::vec3(0.0f, 0.15f, 1.6f), glm::vec3(0.0f, 1.0f, 0.0f),
                      -80.0f, -8.0f);
    camera.setMovementSpeed(1.8f);

    int   mode        = 3;      // 1（默认 POM：先看到最好的效果，再往回退）
    bool  selfShadow  = true;   // 2
    bool  discardOut  = false;  // 3
    bool  showOffset  = false;  // 4
    bool  animate     = true;   // 5
    float heightScale = 0.06f;  // +/-
    float lightAngle  = 0.0f;

    window.setKeyCallback([&](int key, int, int action, int) {
        if (action != GLFW_PRESS) return;
        if (key == GLFW_KEY_ESCAPE) glfwSetWindowShouldClose(window.handle(), GLFW_TRUE);
        if (key == GLFW_KEY_1) {
            mode = (mode + 1) % 4;
            std::printf("[L25] 模式: %s\n", modeName(mode));
        }
        if (key == GLFW_KEY_2) {
            selfShadow = !selfShadow;
            std::printf("[L25] 视差自阴影: %s%s\n", selfShadow ? "开" : "关",
                        selfShadow ? "（凸起在凹陷里投影，深度感的关键）" : "");
        }
        if (key == GLFW_KEY_3) {
            discardOut = !discardOut;
            std::printf("[L25] 越界 UV: %s\n",
                        discardOut ? "discard（墙边会出现缺口，但没有错位图案）"
                                   : "照常平铺（GL_REPEAT，边缘图案会错位）");
        }
        if (key == GLFW_KEY_4) {
            showOffset = !showOffset;
            std::printf("[L25] UV 偏移调试视图: %s\n", showOffset ? "开" : "关");
        }
        if (key == GLFW_KEY_5) {
            animate = !animate;
            std::printf("[L25] 光源绕行: %s\n", animate ? "开" : "停");
        }
        if (key == GLFW_KEY_EQUAL || key == GLFW_KEY_KP_ADD) {
            heightScale = glm::min(heightScale + 0.01f, 0.25f);
            std::printf("[L25] 高度缩放 = %.2f%s\n", heightScale,
                        heightScale > 0.12f ? "（偏大，注意拖影/熔化）" : "");
        }
        if (key == GLFW_KEY_MINUS || key == GLFW_KEY_KP_SUBTRACT) {
            heightScale = glm::max(heightScale - 0.01f, 0.0f);
            std::printf("[L25] 高度缩放 = %.2f%s\n", heightScale,
                        heightScale <= 0.001f ? "（等价于关闭视差）" : "");
        }
        if (key == GLFW_KEY_R) {
            std::printf("[L25] 热重载: %s\n", shader.tryHotReload() ? "ok" : "-");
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

    const glm::vec3 lightColor(1.0f, 0.95f, 0.85f);

    window.setFrameCallback([&](float dt) {
        gfx::Camera::Movement m = gfx::Camera::Movement::None;
        if (window.isKeyDown(GLFW_KEY_W)) m |= gfx::Camera::Movement::Forward;
        if (window.isKeyDown(GLFW_KEY_S)) m |= gfx::Camera::Movement::Back;
        if (window.isKeyDown(GLFW_KEY_A)) m |= gfx::Camera::Movement::Left;
        if (window.isKeyDown(GLFW_KEY_D)) m |= gfx::Camera::Movement::Right;
        if (window.isKeyDown(GLFW_KEY_SPACE))      m |= gfx::Camera::Movement::Up;
        if (window.isKeyDown(GLFW_KEY_LEFT_SHIFT)) m |= gfx::Camera::Movement::Down;
        camera.processKeyboard(m, dt);

        if (animate) lightAngle += dt * 0.7f;
        // 光源贴着墙面绕行（z 很小）：入射角很斜，
        // 自阴影和凹凸的明暗对比才明显。
        const glm::vec3 lightPos(std::cos(lightAngle) * 0.8f,
                                 std::sin(lightAngle) * 0.5f + 0.1f,
                                 0.45f);

        glClearColor(0.02f, 0.025f, 0.04f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        // 墙面只有正面，且开了 discard 时背面也无意义，直接剔除背面。
        glEnable(GL_CULL_FACE);

        const glm::mat4 view = camera.viewMatrix();
        const glm::mat4 proj = camera.projectionMatrix(window.aspect());

        gfx::pushDebugGroup("L25.parallax");
        shader.use();
        shader.setMat4("uView", view);
        shader.setMat4("uProjection", proj);
        shader.setVec3("uLightPos", lightPos);
        shader.setVec3("uViewPos", camera.position());
        shader.setVec3("uLightColor", lightColor);
        shader.setInt("uMode", mode);
        shader.setFloat("uHeightScale", heightScale);
        shader.setBool("uSelfShadow", selfShadow);
        shader.setBool("uDiscardOutside", discardOut);
        shader.setBool("uShowUVOffset", showOffset);
        shader.setInt("uNormalMap", 0);
        shader.setInt("uHeightMap", 1);
        normalTex->bind(0);
        heightTex->bind(1);

        // 墙：2x2，UV 不平铺（uUVScale = 1）。
        // 不平铺是刻意的 —— 越界 discard 的效果只有在不平铺时才看得清。
        {
            glm::mat4 model = glm::scale(glm::mat4(1.0f), glm::vec3(2.0f, 2.0f, 1.0f));
            shader.setMat4("uModel", model);
            shader.setFloat("uUVScale", 1.0f);
            wall.draw();
        }

        // 地面：同一份材质铺在水平面上。
        // 注意 Geometry 的 plane() 切线是左手 UV（T×B = -N），
        // 而 quad() 是右手。同一张法线贴图铺在两者上，
        // 凹凸方向会不一致 —— 这就是「手性」问题的真实现场。
        // 本课因此统一用旋转过的 quad 做地面，避免混入这个变量。
        {
            glm::mat4 model = glm::translate(glm::mat4(1.0f),
                                             glm::vec3(0.0f, -1.0f, 1.0f));
            model = glm::rotate(model, glm::radians(-90.0f),
                                glm::vec3(1.0f, 0.0f, 0.0f));
            model = glm::scale(model, glm::vec3(2.0f, 2.0f, 1.0f));
            shader.setMat4("uModel", model);
            shader.setFloat("uUVScale", 1.0f);
            wall.draw();
        }
        gfx::popDebugGroup();

        {
            lampShader.use();
            lampShader.setMat4("uView", view);
            lampShader.setMat4("uProjection", proj);
            lampShader.setMat4("uModel", glm::translate(glm::mat4(1.0f), lightPos));
            lampShader.setVec3("uColor", lightColor);
            lamp.draw();
        }
    });

    std::printf("[L25] 模式: %s | 高度缩放 = %.2f\n", modeName(mode), heightScale);
    std::printf("[L25] 关键实验：\n");
    std::printf("      · 先贴近墙面并把视角压到掠射角，再按 1 循环模式 —— "
                "正视时看不出差别，掠射时差距是断崖式的。\n");
    std::printf("      · 按 4 看 UV 偏移量：掠射角下偏移暴涨，"
                "这正是 V.xy / V.z 的几何含义。\n");
    std::printf("      · 按 2 关掉自阴影，砖缝立刻失去「深度」。\n");
    std::printf("      · 注意墙面**轮廓仍然是笔直的** —— "
                "视差不改几何，这是它的天花板。\n");

    window.run();
    return 0;
}
