// =============================================================================
// 第 21 课 — 立方体贴图（Cubemaps）：天空盒与环境映射
// =============================================================================
//
// 学习目标：
//   * 理解立方体贴图这种纹理类型：6 张正方形面拼成一个盒子，
//     用**三维方向向量**而不是二维 UV 来采样。
//   * 掌握天空盒的三个关键技巧（详见 skybox.vert 的注释）：
//     局部坐标当方向 / 剥离 view 的平移 / 深度强制为最远 + GL_LEQUAL。
//   * 用 reflect() 和 refract() 实现镜面反射与玻璃折射，
//     并理解这个「假环境」近似成立的边界在哪里。
//
// 原理 —— 为什么方向就够了：
//   立方体贴图存的是「从中心往各个方向看，看到什么颜色」。
//   给定方向 d，硬件取 d 中绝对值最大的分量决定落在哪个面上
//   （例如 |x| 最大且 x > 0 → +X 面），再用另两个分量算出面内坐标。
//   于是「环境」被压缩成一个方向 → 颜色的查询表，
//   反射/折射只需要算出方向，剩下的交给一次纹理采样。
//
// 渲染顺序的讲究（本课刻意做成开关，可以亲手对比）：
//   天空盒应当**最后**画，并配合 glDepthFunc(GL_LEQUAL)。
//   若最先画，天空盒会铺满全屏，随后每个被物体覆盖的像素都要再算一遍
//   ——白算了一整屏的片元着色器（overdraw）。最后画则可以让深度测试
//   先把被占据的像素挡掉，只为真正露出天空的地方付出代价。
//
// 常见陷阱：
//   1. 忘了把 glDepthFunc 改回 GL_LESS。天空盒需要 LEQUAL 才能在
//      深度 == 1.0 时通过；但如果不改回来，下一帧的实体几何会因为
//      「深度相等也通过」而出现 z-fighting 闪烁。
//   2. 天空盒是从**内部**观察的盒子，此时它的三角形绕行方向是反的。
//      若正开着 glCullFace(GL_BACK)（见 L19），天空盒会整个消失。
//      本课直接关掉剔除，简单可靠。
//   3. 立方体贴图不能垂直翻转加载。普通 2D 纹理要翻转是为了对齐 UV
//      原点，而立方体贴图用方向采样，翻转反而会让上下颠倒 ——
//      gfx::Texture::loadCubemap 内部已经处理好（关掉了 stb 的翻转）。
//
// 操作方式：
//   1           — 环境映射模式：反射 / 折射 / 反射+菲涅尔
//   2           — 天空盒绘制时机：最后画（高效）/ 最先画（浪费填充）
//   3           — 开/关 天空盒
//   +/-         — 调整折射率比（看畸变强弱）
//   WASD+鼠标   — 移动视角（走近球体观察反射跟随视角变化）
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
    std::fprintf(stderr, "[L21] 找不到 assets 目录（当前目录: %s）\n",
                 fs::current_path().string().c_str());
    return "assets";
}

const char* modeName(int m) {
    switch (m) {
        case 1:  return "折射（玻璃）";
        case 2:  return "反射 + 菲涅尔（掠射角反射增强）";
        default: return "反射（镜面）";
    }
}

}  // namespace

int main() {
    gfx::Window window({"L21 — 立方体贴图（天空盒与环境映射）", 1280, 720});
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    const std::string assets = findAssetsRoot();

    gfx::Shader skyShader(assets + "/shaders/skybox.vert", assets + "/shaders/skybox.frag");
    // env_map.frag 复用 lit.vert 的顶点输出（世界空间位置 + 法线）。
    gfx::Shader envShader(assets + "/shaders/lit.vert",    assets + "/shaders/env_map.frag");
    if (!skyShader.valid() || !envShader.valid()) return 1;

    // 6 个面的文件名顺序必须是 [+X, -X, +Y, -Y, +Z, -Z]。
    const std::string faces[6] = {
        "px.png", "nx.png", "py.png", "ny.png", "pz.png", "nz.png",
    };
    gfx::TexturePtr skybox = gfx::Texture::loadCubemap(assets + "/textures/skybox", faces);
    if (!skybox || !skybox->id()) {
        std::fprintf(stderr, "[L21] 天空盒加载失败，检查 assets/textures/skybox。\n");
        return 1;
    }

    gfx::Mesh skyCube(gfx::geometry::cube(1.0f), "L21.skyCube");
    gfx::Mesh sphere(gfx::geometry::sphere(1.0f, 48, 24), "L21.sphere");
    gfx::Mesh cube(gfx::geometry::cube(1.0f), "L21.cube");
    gfx::Mesh torus(gfx::geometry::torus(0.55f, 0.22f, 48, 24), "L21.torus");

    auto applyStaticUniforms = [&] {
        skyShader.use();
        skyShader.setInt("uSkybox", 0);
        envShader.use();
        envShader.setInt("uSkybox", 0);
        envShader.setFloat("uUVScale", 1.0f);
    };
    applyStaticUniforms();

    gfx::Camera camera(glm::vec3(0.0f, 0.8f, 6.0f), glm::vec3(0.0f, 1.0f, 0.0f),
                      -90.0f, -5.0f);
    camera.setMovementSpeed(4.0f);

    // --- 本课的开关 ---------------------------------------------------------
    int   envMode      = 0;      // 1
    bool  skyboxLast   = true;   // 2（默认最后画 = 高效）
    bool  skyboxOn     = true;   // 3
    float refractRatio = 1.0f / 1.52f;  // +/-（空气 → 玻璃）

    window.setKeyCallback([&](int key, int, int action, int) {
        if (action != GLFW_PRESS) return;
        if (key == GLFW_KEY_ESCAPE) glfwSetWindowShouldClose(window.handle(), GLFW_TRUE);
        if (key == GLFW_KEY_1) {
            envMode = (envMode + 1) % 3;
            std::printf("[L21] 环境映射模式: %s\n", modeName(envMode));
        }
        if (key == GLFW_KEY_2) {
            skyboxLast = !skyboxLast;
            std::printf("[L21] 天空盒绘制时机: %s\n",
                        skyboxLast ? "最后画（深度测试挡掉被覆盖像素，高效）"
                                   : "最先画（整屏 overdraw，浪费填充）");
        }
        if (key == GLFW_KEY_3) {
            skyboxOn = !skyboxOn;
            std::printf("[L21] 天空盒: %s\n", skyboxOn ? "开" : "关");
        }
        if (key == GLFW_KEY_EQUAL || key == GLFW_KEY_KP_ADD) {
            refractRatio = glm::min(refractRatio + 0.02f, 1.0f);
            std::printf("[L21] 折射率比 eta = %.3f\n", refractRatio);
        }
        if (key == GLFW_KEY_MINUS || key == GLFW_KEY_KP_SUBTRACT) {
            refractRatio = glm::max(refractRatio - 0.02f, 0.30f);
            std::printf("[L21] 折射率比 eta = %.3f\n", refractRatio);
        }
        if (key == GLFW_KEY_R) {
            const bool a = skyShader.tryHotReload();
            const bool b = envShader.tryHotReload();
            if (a || b) applyStaticUniforms();
            std::printf("[L21] 热重载: sky=%s env=%s\n", a ? "ok" : "-", b ? "ok" : "-");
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

    // 天空盒 pass：抽成 lambda，因为要在「最先」和「最后」两个位置调用。
    auto drawSkybox = [&](const glm::mat4& view, const glm::mat4& proj) {
        if (!skyboxOn) return;
        gfx::pushDebugGroup("L21.skybox");

        // 陷阱 1：深度 == 1.0 时也要通过，所以临时改成 GL_LEQUAL。
        glDepthFunc(GL_LEQUAL);
        // 陷阱 2：从盒子内部看，三角形绕行方向是反的；关掉剔除最省心。
        glDisable(GL_CULL_FACE);
        // 天空盒不该遮挡任何东西，也不需要留下深度记录。
        glDepthMask(GL_FALSE);

        skyShader.use();
        // 技巧 2：mat4 → mat3 → mat4 丢弃平移，只保留相机的旋转。
        skyShader.setMat4("uView", glm::mat4(glm::mat3(view)));
        skyShader.setMat4("uProjection", proj);
        skybox->bind(0);
        skyCube.draw();

        // 必须复原，否则影响后续/下一帧的实体几何（陷阱 1）。
        glDepthMask(GL_TRUE);
        glDepthFunc(GL_LESS);
        gfx::popDebugGroup();
    };

    window.setFrameCallback([&](float dt) {
        gfx::Camera::Movement m = gfx::Camera::Movement::None;
        if (window.isKeyDown(GLFW_KEY_W)) m |= gfx::Camera::Movement::Forward;
        if (window.isKeyDown(GLFW_KEY_S)) m |= gfx::Camera::Movement::Back;
        if (window.isKeyDown(GLFW_KEY_A)) m |= gfx::Camera::Movement::Left;
        if (window.isKeyDown(GLFW_KEY_D)) m |= gfx::Camera::Movement::Right;
        if (window.isKeyDown(GLFW_KEY_SPACE))      m |= gfx::Camera::Movement::Up;
        if (window.isKeyDown(GLFW_KEY_LEFT_SHIFT)) m |= gfx::Camera::Movement::Down;
        camera.processKeyboard(m, dt);

        glClearColor(0.02f, 0.02f, 0.04f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);

        const glm::mat4 view = camera.viewMatrix();
        const glm::mat4 proj = camera.projectionMatrix(window.aspect());
        const float t = static_cast<float>(glfwGetTime());

        // 「最先画」的低效路径：整屏都被天空盒填一遍，
        // 之后物体再覆盖上去 —— 那部分天空的着色计算完全白做。
        if (!skyboxLast) drawSkybox(view, proj);

        // --- 环境映射的三个物体 ----------------------------------------------
        gfx::pushDebugGroup("L21.env_objects");
        envShader.use();
        envShader.setMat4("uView", view);
        envShader.setMat4("uProjection", proj);
        envShader.setVec3("uViewPos", camera.position());
        envShader.setInt("uMode", envMode);
        envShader.setFloat("uRefractRatio", refractRatio);
        envShader.setFloat("uUVScale", 1.0f);
        skybox->bind(0);

        // 中央：球体 —— 曲面上最容易看清环境是怎么被「贴」上去的。
        envShader.setVec3("uTint", glm::vec3(1.0f));
        {
            glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.6f, 0.0f));
            model = glm::scale(model, glm::vec3(1.1f));
            envShader.setMat4("uModel", model);
            sphere.draw();
        }

        // 左侧：立方体 —— 平面上每个面的反射方向是常量，
        // 所以整个面呈现单一的环境色块，与球体形成鲜明对比。
        envShader.setVec3("uTint", glm::vec3(0.85f, 0.95f, 1.0f));
        {
            glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(-2.6f, 0.4f, -0.6f));
            model = glm::rotate(model, t * 0.35f, glm::vec3(0.25f, 1.0f, 0.15f));
            envShader.setMat4("uModel", model);
            cube.draw();
        }

        // 右侧：圆环 —— 法线变化最剧烈，折射的畸变在这里最夸张。
        envShader.setVec3("uTint", glm::vec3(1.0f, 0.95f, 0.85f));
        {
            glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(2.6f, 0.5f, -0.4f));
            model = glm::rotate(model, t * 0.5f, glm::vec3(1.0f, 0.4f, 0.0f));
            model = glm::scale(model, glm::vec3(1.6f));
            envShader.setMat4("uModel", model);
            torus.draw();
        }
        gfx::popDebugGroup();

        // 「最后画」的高效路径（默认）：此时深度缓冲已经填好，
        // 被物体占据的像素会被 GL_LEQUAL 直接挡掉，不进片元着色器。
        if (skyboxLast) drawSkybox(view, proj);
    });

    window.run();
    return 0;
}
