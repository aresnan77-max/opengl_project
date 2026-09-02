// =============================================================================
// 第 30 课 — PBR 直接光照：金属度 × 粗糙度球阵
// =============================================================================
//
// 学习目标：
//   * 把 L29 的单球 BRDF 扩展成经典的 PBR 演示：一片 7×7 的球阵，
//     横轴扫过粗糙度（0→1），纵轴扫过金属度（0→1），一屏看尽参数空间。
//   * 直观理解 metallic 与 roughness 是**两个正交的旋钮**：
//       - 金属度：控制"有没有漫反射 / 高光是否带 albedo 颜色"。
//       - 粗糙度：控制"高光是锐利小点还是弥散大片"。
//   * 体会多光源在 PBR 里只是逐光源线性相加，能量守恒 + 色调映射
//     让强光叠加也不会脏掉。
//
// -----------------------------------------------------------------------------
// 观察要点
// -----------------------------------------------------------------------------
//   * 最上排（金属度 0，非金属）：能看到均匀的漫反射底色 + 白色小高光。
//   * 最下排（金属度 1，金属）：漫反射几乎消失，整颗球靠环境/高光"点亮"，
//     且高光染上了 albedo 的颜色。粗糙度大的金属球会明显偏暗——
//     因为这一课还没有 IBL（环境反射），金属缺少环境光就"没东西可反射"。
//     这正是引出 L31 IBL 的动机：金属离开环境光就是不完整的。
//   * 从左到右：高光斑点从针尖扩散成柔和的一大片。
//
// 操作方式：
//   1           — 光源绕行动画开关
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

#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

namespace {

constexpr int kRows    = 7;   // 金属度维度
constexpr int kCols    = 7;   // 粗糙度维度
constexpr float kSpace = 2.5f;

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
    std::fprintf(stderr, "[L30] 找不到 assets 目录（当前目录: %s）\n",
                 fs::current_path().string().c_str());
    return "assets";
}

}  // namespace

int main() {
    gfx::Window window({"L30 — PBR 直接光照（金属度 × 粗糙度球阵）", 1280, 720});
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    const std::string assets = findAssetsRoot();

    gfx::Shader pbr(assets + "/shaders/pbr.vert",
                   assets + "/shaders/pbr_direct.frag");
    gfx::Shader lampShader(assets + "/shaders/flat.vert",
                          assets + "/shaders/flat.frag");
    if (!pbr.valid() || !lampShader.valid()) return 1;

    gfx::Mesh ball(gfx::geometry::sphere(1.0f, 64, 32), "L30.ball");
    gfx::Mesh lamp(gfx::geometry::sphere(0.12f, 16, 8), "L30.lamp");

    // 把相机摆在球阵正前方，视野刚好罩住整片。
    gfx::Camera camera(glm::vec3(0.0f, 0.0f, 20.0f), glm::vec3(0.0f, 1.0f, 0.0f),
                      -90.0f, 0.0f);
    camera.setMovementSpeed(8.0f);

    const std::array<glm::vec3, 4> baseLightPos = {{
        {-10.0f,  10.0f, 10.0f}, {10.0f, 10.0f, 10.0f},
        {-10.0f, -10.0f, 10.0f}, {10.0f, -10.0f, 10.0f},
    }};
    const glm::vec3 lightColor(300.0f);   // 距离远，需要很强的辐射通量

    const glm::vec3 albedo(0.5f, 0.0f, 0.0f);  // 统一红色底，突出参数差异
    bool  animate = true;

    window.setKeyCallback([&](int key, int, int action, int) {
        if (action != GLFW_PRESS) return;
        if (key == GLFW_KEY_ESCAPE) glfwSetWindowShouldClose(window.handle(), GLFW_TRUE);
        if (key == GLFW_KEY_1) {
            animate = !animate;
            std::printf("[L30] 光源绕行: %s\n", animate ? "开" : "停");
        }
        if (key == GLFW_KEY_R) {
            std::printf("[L30] 热重载: %s\n", pbr.tryHotReload() ? "ok" : "-");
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
    float lightAngle = 0.0f;

    window.setFrameCallback([&](float dt) {
        gfx::Camera::Movement m = gfx::Camera::Movement::None;
        if (window.isKeyDown(GLFW_KEY_W)) m |= gfx::Camera::Movement::Forward;
        if (window.isKeyDown(GLFW_KEY_S)) m |= gfx::Camera::Movement::Back;
        if (window.isKeyDown(GLFW_KEY_A)) m |= gfx::Camera::Movement::Left;
        if (window.isKeyDown(GLFW_KEY_D)) m |= gfx::Camera::Movement::Right;
        camera.processKeyboard(m, dt);

        if (animate) lightAngle += dt * 0.3f;
        const glm::mat4 spin =
            glm::rotate(glm::mat4(1.0f), lightAngle, glm::vec3(0.0f, 0.0f, 1.0f));
        std::array<glm::vec3, 4> lightPos;
        for (int i = 0; i < 4; ++i)
            lightPos[i] = glm::vec3(spin * glm::vec4(baseLightPos[i], 1.0f));

        glClearColor(0.02f, 0.02f, 0.03f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        const glm::mat4 view = camera.viewMatrix();
        const glm::mat4 proj = camera.projectionMatrix(window.aspect());

        gfx::pushDebugGroup("L30.grid");
        pbr.use();
        pbr.setMat4("uView", view);
        pbr.setMat4("uProjection", proj);
        pbr.setVec3("uCamPos", camera.position());
        pbr.setInt("uLightCount", 4);
        for (int i = 0; i < 4; ++i) {
            pbr.setVec3("uLightPositions[" + std::to_string(i) + "]", lightPos[i]);
            pbr.setVec3("uLightColors[" + std::to_string(i) + "]", lightColor);
        }
        pbr.setVec3("uAlbedo", albedo);
        pbr.setFloat("uAO", 1.0f);

        for (int row = 0; row < kRows; ++row) {
            // 金属度 0→1；夹一点点避免 0/1 的极端边界。
            const float metallic = static_cast<float>(row) / (kRows - 1);
            pbr.setFloat("uMetallic", metallic);
            for (int col = 0; col < kCols; ++col) {
                const float roughness =
                    glm::clamp(static_cast<float>(col) / (kCols - 1), 0.05f, 1.0f);
                pbr.setFloat("uRoughness", roughness);

                glm::vec3 pos((col - (kCols - 1) / 2.0f) * kSpace,
                              (row - (kRows - 1) / 2.0f) * kSpace, 0.0f);
                pbr.setMat4("uModel", glm::translate(glm::mat4(1.0f), pos));
                ball.draw();
            }
        }
        gfx::popDebugGroup();

        lampShader.use();
        lampShader.setMat4("uView", view);
        lampShader.setMat4("uProjection", proj);
        for (int i = 0; i < 4; ++i) {
            lampShader.setMat4("uModel", glm::translate(glm::mat4(1.0f), lightPos[i]));
            lampShader.setVec3("uColor", glm::vec3(1.0f));
            lamp.draw();
        }
    });

    std::printf("[L30] %dx%d 球阵：纵轴金属度(0→1)，横轴粗糙度(0→1)。\n", kRows, kCols);
    std::printf("[L30] 注意最下排粗糙金属球偏暗——缺少环境反射，正是 L31 IBL 要解决的。\n");

    window.run();
    return 0;
}
