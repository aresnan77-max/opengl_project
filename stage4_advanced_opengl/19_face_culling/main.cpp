// =============================================================================
// 第 19 课 — 面剔除（Face Culling）
// =============================================================================
//
// 学习目标：
//   * 理解「正面 / 背面」是由三角形在屏幕上的**绕行方向**定义的，
//     而不是由法线定义的。
//   * 掌握三个 API：
//       glEnable(GL_CULL_FACE)  —— 开启剔除（默认关闭）
//       glCullFace(GL_BACK/GL_FRONT/GL_FRONT_AND_BACK) —— 剔掉哪一边
//       glFrontFace(GL_CCW/GL_CW) —— 规定哪种绕行方向算「正面」
//   * 亲眼看到剔除既是**性能优化**，也可能是**渲染 bug 的来源**。
//
// 原理：
//   一个封闭的实体（如立方体）无论从哪个角度看，都有大约一半的面
//   朝向背离相机 —— 它们必然被前面的面完全遮住。这些面照样要走完
//   顶点变换 + 光栅化 + 深度测试，纯属浪费。
//
//   GPU 判断朝向的方法非常廉价：把三角形三个顶点投影到屏幕后，
//   按索引顺序看它们是逆时针还是顺时针排列。约定（GL_CCW，默认）：
//   逆时针 = 正面。所以模型的三角形索引顺序必须「从外部看是逆时针」，
//   这是所有建模工具和几何生成器都遵守的惯例
//   （gfx::geometry 的立方体也是这样构造的）。
//
// 什么时候会踩坑：
//   1. 单面几何体（草片、旗子、树叶、地面 quad）没有「里外」之分，
//      从背后看就整片消失。这类物体必须临时 glDisable(GL_CULL_FACE)。
//   2. 负数缩放（如 scale(-1,1,1) 做镜像）会把绕行方向整体反转，
//      导致整个模型「里翻外」—— 本课的开关 4 就是复现这个经典 bug。
//   3. 模型本身索引顺序错误（部分导出器会搞反），表现为模型看起来
//      「破了洞」。此时 glFrontFace(GL_CW) 可以救急。
//
// 操作方式：
//   1           — 开/关 GL_CULL_FACE
//   2           — 剔除面在 BACK / FRONT 之间切换（FRONT = 只看到内壁）
//   3           — glFrontFace 在 CCW / CW 之间切换（等价于反转「正反」定义）
//   4           — 给右侧立方体施加 scale(-1,1,1) 镜像，复现「里翻外」bug
//   5           — 开/关「按朝向着色」（青=正面 / 洋红=背面）
//   WASD+鼠标   — 移动视角；**请走进中间那个大立方体内部**，
//                 从里面观察剔除对「能否看到内壁」的影响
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
    std::fprintf(stderr, "[L19] 找不到 assets 目录（当前目录: %s）\n",
                 fs::current_path().string().c_str());
    return "assets";
}

const char* cullFaceName(GLenum f) {
    return f == GL_BACK ? "GL_BACK（剔背面，常规）" : "GL_FRONT（剔正面，只剩内壁）";
}

}  // namespace

int main() {
    gfx::Window window({"L19 — 面剔除", 1280, 720});
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    const std::string assets = findAssetsRoot();

    // facing.frag 复用 lit.vert 的顶点输出。
    gfx::Shader shader(assets + "/shaders/lit.vert", assets + "/shaders/facing.frag");
    if (!shader.valid()) return 1;

    gfx::Mesh cube(gfx::geometry::cube(1.0f), "L19.cube");
    gfx::Mesh quad(gfx::geometry::quad(1.0f), "L19.quad");
    gfx::Mesh sphere(gfx::geometry::sphere(1.0f, 32, 16), "L19.sphere");

    const glm::vec3 lightDir(-0.35f, -1.0f, -0.45f);

    auto applyStaticUniforms = [&] {
        shader.use();
        shader.setVec3("uLightDir", lightDir);
        shader.setVec3("uFrontColor", glm::vec3(0.25f, 0.85f, 0.85f));  // 青
        shader.setVec3("uBackColor",  glm::vec3(0.95f, 0.25f, 0.75f));  // 洋红
        shader.setFloat("uUVScale", 1.0f);
    };
    applyStaticUniforms();

    gfx::Camera camera(glm::vec3(0.0f, 1.0f, 7.5f), glm::vec3(0.0f, 1.0f, 0.0f),
                      -90.0f, -5.0f);
    camera.setMovementSpeed(4.0f);

    // --- 本课的开关 ---------------------------------------------------------
    bool   cullEnabled   = true;    // 1
    GLenum cullFace      = GL_BACK; // 2
    GLenum frontFace     = GL_CCW;  // 3
    bool   mirrorScale   = false;   // 4
    bool   colorByFacing = true;    // 5

    window.setKeyCallback([&](int key, int, int action, int) {
        if (action != GLFW_PRESS) return;
        if (key == GLFW_KEY_ESCAPE) glfwSetWindowShouldClose(window.handle(), GLFW_TRUE);
        if (key == GLFW_KEY_1) {
            cullEnabled = !cullEnabled;
            std::printf("[L19] GL_CULL_FACE: %s\n", cullEnabled ? "开" : "关");
        }
        if (key == GLFW_KEY_2) {
            cullFace = (cullFace == GL_BACK) ? GL_FRONT : GL_BACK;
            std::printf("[L19] glCullFace: %s\n", cullFaceName(cullFace));
        }
        if (key == GLFW_KEY_3) {
            frontFace = (frontFace == GL_CCW) ? GL_CW : GL_CCW;
            std::printf("[L19] glFrontFace: %s\n",
                        frontFace == GL_CCW ? "GL_CCW（默认）" : "GL_CW（正反定义反转）");
        }
        if (key == GLFW_KEY_4) {
            mirrorScale = !mirrorScale;
            std::printf("[L19] 右侧立方体镜像 scale(-1,1,1): %s%s\n",
                        mirrorScale ? "开" : "关",
                        mirrorScale ? "（绕行方向被反转 → 里翻外）" : "");
        }
        if (key == GLFW_KEY_5) {
            colorByFacing = !colorByFacing;
            std::printf("[L19] 按朝向着色: %s\n", colorByFacing ? "开" : "关");
        }
        if (key == GLFW_KEY_R) {
            const bool ok = shader.tryHotReload();
            if (ok) applyStaticUniforms();
            std::printf("[L19] 热重载着色器: %s\n", ok ? "成功" : "失败");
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

    window.setFrameCallback([&](float dt) {
        gfx::Camera::Movement m = gfx::Camera::Movement::None;
        if (window.isKeyDown(GLFW_KEY_W)) m |= gfx::Camera::Movement::Forward;
        if (window.isKeyDown(GLFW_KEY_S)) m |= gfx::Camera::Movement::Back;
        if (window.isKeyDown(GLFW_KEY_A)) m |= gfx::Camera::Movement::Left;
        if (window.isKeyDown(GLFW_KEY_D)) m |= gfx::Camera::Movement::Right;
        if (window.isKeyDown(GLFW_KEY_SPACE))      m |= gfx::Camera::Movement::Up;
        if (window.isKeyDown(GLFW_KEY_LEFT_SHIFT)) m |= gfx::Camera::Movement::Down;
        camera.processKeyboard(m, dt);

        glClearColor(0.07f, 0.08f, 0.11f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);

        // 每帧应用当前的剔除配置。
        if (cullEnabled) glEnable(GL_CULL_FACE);
        else             glDisable(GL_CULL_FACE);
        glCullFace(cullFace);
        glFrontFace(frontFace);

        shader.use();
        shader.setMat4("uView", camera.viewMatrix());
        shader.setMat4("uProjection", camera.projectionMatrix(window.aspect()));
        shader.setBool("uColorByFacing", colorByFacing);
        shader.setFloat("uUVScale", 1.0f);

        const float t = static_cast<float>(glfwGetTime());

        // --- 中间：一个大立方体，供相机走进去从内部观察 ----------------------
        // 开启剔背面时，从内部看到的全是背面 → 整个盒子「消失」，
        // 这正是「天空盒必须剔正面或干脆关剔除」的原因。
        gfx::pushDebugGroup("L19.room_cube");
        shader.setVec3("uColor", glm::vec3(0.55f, 0.6f, 0.7f));
        shader.setMat4("uModel", glm::scale(glm::mat4(1.0f), glm::vec3(4.0f)));
        cube.draw();
        gfx::popDebugGroup();

        // --- 左侧：正常的旋转立方体（对照组） --------------------------------
        gfx::pushDebugGroup("L19.normal_cube");
        {
            glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(-2.4f, 0.0f, 0.0f));
            model = glm::rotate(model, t * 0.6f, glm::vec3(0.3f, 1.0f, 0.2f));
            shader.setVec3("uColor", glm::vec3(0.9f, 0.6f, 0.35f));
            shader.setMat4("uModel", model);
            cube.draw();
        }
        gfx::popDebugGroup();

        // --- 右侧：可镜像的立方体，演示负缩放反转绕行方向 ---------------------
        gfx::pushDebugGroup("L19.mirrored_cube");
        {
            glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(2.4f, 0.0f, 0.0f));
            model = glm::rotate(model, t * 0.6f, glm::vec3(0.3f, 1.0f, 0.2f));
            if (mirrorScale) {
                // 行列式为负的变换会翻转三角形在屏幕上的绕行方向：
                // 原本逆时针的正面变成顺时针，于是被当作背面剔掉。
                // 真实项目里的对策是：检测 model 矩阵行列式的符号，
                // 为负时临时切换 glFrontFace。
                model = glm::scale(model, glm::vec3(-1.0f, 1.0f, 1.0f));
            }
            shader.setVec3("uColor", glm::vec3(0.45f, 0.85f, 0.5f));
            shader.setMat4("uModel", model);
            cube.draw();
        }
        gfx::popDebugGroup();

        // --- 上方：单面 quad —— 剔除对「无里外」几何体的破坏 ------------------
        // 这片 quad 只有一层三角形，从背后看时它的绕行方向是反的，
        // 因此开启剔除后从一侧完全看不到它。真实项目中这类物体
        // （草、旗、树叶）必须单独关闭剔除。
        gfx::pushDebugGroup("L19.single_sided_quad");
        {
            glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 2.6f, 0.0f));
            model = glm::rotate(model, t * 0.4f, glm::vec3(0.0f, 1.0f, 0.0f));
            model = glm::scale(model, glm::vec3(1.8f));
            shader.setVec3("uColor", glm::vec3(0.95f, 0.85f, 0.4f));
            shader.setMat4("uModel", model);
            quad.draw();
        }
        gfx::popDebugGroup();

        // --- 下方：球体 —— 剔除节省的三角形量在曲面上最直观 -------------------
        gfx::pushDebugGroup("L19.sphere");
        {
            glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -2.4f, 0.0f));
            model = glm::scale(model, glm::vec3(0.9f));
            shader.setVec3("uColor", glm::vec3(0.7f, 0.5f, 0.9f));
            shader.setMat4("uModel", model);
            sphere.draw();
        }
        gfx::popDebugGroup();

        // 恢复默认，避免状态泄漏到下一帧。
        glDisable(GL_CULL_FACE);
        glFrontFace(GL_CCW);
    });

    window.run();
    return 0;
}
