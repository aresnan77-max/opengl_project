// =============================================================================
// 第 29 课 — PBR 理论：Cook-Torrance 微表面 BRDF 的拆解
// =============================================================================
//
// 学习目标：
//   * 建立基于物理的渲染（PBR）的核心心智模型：反射方程 = 漫反射项 + 镜面项，
//     镜面项 = D·F·G / (4·NoV·NoL)。
//   * 用一个可交互的单球，把 D（法线分布）、F（菲涅尔）、G（几何遮蔽）
//     三项**分别可视化**，理解它们各自随粗糙度/视角如何变化。
//   * 掌握金属工作流的两个约定：F0 由 metallic 在 0.04 与 albedo 间插值；
//     金属漫反射为 0。
//   * 理解为什么 PBR 必须在线性空间计算，最后再做色调映射 + gamma。
//
// -----------------------------------------------------------------------------
// 为什么叫"基于物理"
// -----------------------------------------------------------------------------
//   Phong/Blinn-Phong 的高光是"看起来对"的经验公式，参数没有物理含义，
//   换个光照环境就穿帮。PBR 则要求 BRDF 满足能量守恒（反射的光不超过入射），
//   并用微表面理论解释高光形状：表面由无数微小镜面组成，越粗糙朝向越发散，
//   高光就越大越暗；越光滑朝向越一致，高光就越小越亮。同一套材质参数
//   （albedo/metallic/roughness）在任何光照下都表现一致，这才是 PBR 的价值。
//
// -----------------------------------------------------------------------------
// 操作方式
// -----------------------------------------------------------------------------
//   0           — 完整 PBR 结果
//   1/2/3       — 单独显示 D / G / F 项
//   4/5         — 单独显示 漫反射 / 镜面 分量
//   6           — 可视化法线
//   ↑/↓         — 增减粗糙度 roughness
//   ←/→         — 增减金属度 metallic
//   Tab         — 在几组预设材质间切换（塑料/橡胶/金/银）
//   鼠标 + WASD  — 移动视角，滚轮缩放
//   R           — 热重载着色器
//   ESC         — 退出
//
//   建议：先按 1/2/3 分别观察三项，再拖动 ↑/↓ 看 D 项如何随粗糙度收窄/发散。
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

#include <array>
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
    std::fprintf(stderr, "[L29] 找不到 assets 目录（当前目录: %s）\n",
                 fs::current_path().string().c_str());
    return "assets";
}

struct Material {
    const char* name;
    glm::vec3   albedo;
    float       metallic;
    float       roughness;
};

// 几组典型材质，展示 metallic/roughness 的语义。
constexpr std::array<Material, 4> kPresets = {{
    {"红塑料", {0.90f, 0.05f, 0.05f}, 0.0f, 0.35f},
    {"黑橡胶", {0.02f, 0.02f, 0.02f}, 0.0f, 0.85f},
    {"黄金",   {1.00f, 0.78f, 0.34f}, 1.0f, 0.20f},
    {"白银",   {0.95f, 0.93f, 0.88f}, 1.0f, 0.10f},
}};

const char* debugName(int mode) {
    switch (mode) {
        case 0: return "完整 PBR";
        case 1: return "D 法线分布";
        case 2: return "G 几何遮蔽";
        case 3: return "F 菲涅尔";
        case 4: return "漫反射项";
        case 5: return "镜面项";
        case 6: return "法线";
        default: return "?";
    }
}

}  // namespace

int main() {
    gfx::Window window({"L29 — PBR 理论（Cook-Torrance BRDF）", 1280, 720});
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    const std::string assets = findAssetsRoot();

    gfx::Shader pbr(assets + "/shaders/pbr.vert",
                   assets + "/shaders/pbr_theory.frag");
    gfx::Shader lampShader(assets + "/shaders/flat.vert",
                          assets + "/shaders/flat.frag");
    if (!pbr.valid() || !lampShader.valid()) return 1;

    gfx::Mesh ball(gfx::geometry::sphere(1.0f, 96, 48), "L29.ball");
    gfx::Mesh lamp(gfx::geometry::sphere(0.06f, 16, 8), "L29.lamp");

    gfx::Camera camera(glm::vec3(0.0f, 0.0f, 4.0f), glm::vec3(0.0f, 1.0f, 0.0f),
                      -90.0f, 0.0f);
    camera.setMovementSpeed(3.0f);

    // 四个环绕点光源：强度很高（PBR 用物理平方反比衰减，近处才够亮）。
    const std::array<glm::vec3, 4> lightPositions = {{
        {-4.0f,  4.0f, 4.0f}, {4.0f, 4.0f, 4.0f},
        {-4.0f, -4.0f, 4.0f}, {4.0f, -4.0f, 4.0f},
    }};
    const std::array<glm::vec3, 4> lightColors = {{
        glm::vec3(120.0f), glm::vec3(120.0f),
        glm::vec3(120.0f), glm::vec3(120.0f),
    }};

    int   preset    = 2;                        // 默认黄金
    glm::vec3 albedo = kPresets[preset].albedo;
    float metallic  = kPresets[preset].metallic;
    float roughness = kPresets[preset].roughness;
    int   debugMode = 0;

    window.setKeyCallback([&](int key, int, int action, int) {
        if (action != GLFW_PRESS && action != GLFW_REPEAT) return;
        if (action == GLFW_PRESS && key == GLFW_KEY_ESCAPE)
            glfwSetWindowShouldClose(window.handle(), GLFW_TRUE);
        if (action == GLFW_PRESS && key >= GLFW_KEY_0 && key <= GLFW_KEY_6) {
            debugMode = key - GLFW_KEY_0;
            std::printf("[L29] 显示: %s\n", debugName(debugMode));
        }
        if (key == GLFW_KEY_UP) {
            roughness = glm::min(roughness + 0.05f, 1.0f);
            std::printf("[L29] roughness = %.2f\n", roughness);
        }
        if (key == GLFW_KEY_DOWN) {
            roughness = glm::max(roughness - 0.05f, 0.02f);
            std::printf("[L29] roughness = %.2f\n", roughness);
        }
        if (key == GLFW_KEY_RIGHT) {
            metallic = glm::min(metallic + 0.1f, 1.0f);
            std::printf("[L29] metallic = %.2f\n", metallic);
        }
        if (key == GLFW_KEY_LEFT) {
            metallic = glm::max(metallic - 0.1f, 0.0f);
            std::printf("[L29] metallic = %.2f\n", metallic);
        }
        if (action == GLFW_PRESS && key == GLFW_KEY_TAB) {
            preset    = (preset + 1) % static_cast<int>(kPresets.size());
            albedo    = kPresets[preset].albedo;
            metallic  = kPresets[preset].metallic;
            roughness = kPresets[preset].roughness;
            std::printf("[L29] 预设材质: %s (metallic=%.1f roughness=%.2f)\n",
                        kPresets[preset].name, metallic, roughness);
        }
        if (action == GLFW_PRESS && key == GLFW_KEY_R) {
            std::printf("[L29] 热重载: %s\n", pbr.tryHotReload() ? "ok" : "-");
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

    glEnable(GL_DEPTH_TEST);

    window.setFrameCallback([&](float dt) {
        gfx::Camera::Movement m = gfx::Camera::Movement::None;
        if (window.isKeyDown(GLFW_KEY_W)) m |= gfx::Camera::Movement::Forward;
        if (window.isKeyDown(GLFW_KEY_S)) m |= gfx::Camera::Movement::Back;
        if (window.isKeyDown(GLFW_KEY_A)) m |= gfx::Camera::Movement::Left;
        if (window.isKeyDown(GLFW_KEY_D)) m |= gfx::Camera::Movement::Right;
        camera.processKeyboard(m, dt);

        glClearColor(0.02f, 0.02f, 0.03f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        const glm::mat4 view = camera.viewMatrix();
        const glm::mat4 proj = camera.projectionMatrix(window.aspect());

        gfx::pushDebugGroup("L29.pbr");
        pbr.use();
        pbr.setMat4("uView", view);
        pbr.setMat4("uProjection", proj);
        pbr.setMat4("uModel", glm::mat4(1.0f));
        pbr.setVec3("uCamPos", camera.position());
        pbr.setInt("uLightCount", 4);
        for (int i = 0; i < 4; ++i) {
            pbr.setVec3("uLightPositions[" + std::to_string(i) + "]", lightPositions[i]);
            pbr.setVec3("uLightColors[" + std::to_string(i) + "]", lightColors[i]);
        }
        pbr.setVec3("uAlbedo", albedo);
        pbr.setFloat("uMetallic", metallic);
        pbr.setFloat("uRoughness", roughness);
        pbr.setFloat("uAO", 1.0f);
        pbr.setInt("uDebugMode", debugMode);
        ball.draw();
        gfx::popDebugGroup();

        // 用小球标出四个光源的位置。
        lampShader.use();
        lampShader.setMat4("uView", view);
        lampShader.setMat4("uProjection", proj);
        for (int i = 0; i < 4; ++i) {
            lampShader.setMat4("uModel",
                               glm::translate(glm::mat4(1.0f), lightPositions[i]));
            lampShader.setVec3("uColor", glm::vec3(1.0f));
            lamp.draw();
        }
    });

    std::printf("[L29] 预设=%s  metallic=%.1f roughness=%.2f\n",
                kPresets[preset].name, metallic, roughness);
    std::printf("[L29] 按 1/2/3 分别观察 D/G/F，↑↓ 调粗糙度，←→ 调金属度，Tab 换材质。\n");

    window.run();
    return 0;
}
