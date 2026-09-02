// =============================================================================
// 第 28 课 — 法线贴图 + 阴影（组合）：把 Stage 5 收束成一个完整表面
// =============================================================================
//
// 学习目标：
//   * 把 L24（法线贴图）与 L26（定向光阴影）组合进同一个 pass，
//     理解它们如何在同一个表面上各管一个"尺度"的明暗。
//   * 认识组合时才会暴露的问题：阴影 bias 该用几何法线还是扰动法线。
//   * 通过四种开关组合（法线贴图 × 阴影）亲眼确认两种效果彼此正交。
//   * 作为 Stage 5 的总结：真实感 = 多尺度明暗线索的叠加。
//
// -----------------------------------------------------------------------------
// 两种技术在做的事，其实处在不同的"尺度"
// -----------------------------------------------------------------------------
//   阴影贴图      大尺度：一个物体挡住另一个物体的光（几米级）。
//   法线贴图      小尺度：表面自身的凹凸如何反射光（毫米级）。
// 它们从不冲突，因为改的是光照方程的不同部分：
//   阴影 → (1 - shadow) 这个遮蔽系数；
//   法线 → diffuse/specular 里那个 N。
// 把两者相乘/相加地组合起来，画面才同时有"体量感"和"质感"。
//
// -----------------------------------------------------------------------------
// 组合时唯一的新坑：bias 用哪个法线
// -----------------------------------------------------------------------------
// 斜率 bias = f(dot(N, L))。若 N 用法线贴图扰动后的高频法线，
// bias 会逐像素剧烈跳动，在平坦墙面上凭空制造条纹。
// 正确做法是 bias 用**几何法线**（平滑），
// 而漫反射/高光仍用扰动法线。combined.frag 里两者分开保存。
//
// 两趟结构与 L26 完全一致（深度 pass + 着色 pass），此处不再赘述，
// 只是着色 pass 换成了带 TBN 的 combined 着色器。
//
// 操作方式：
//   1           — 法线贴图开关
//   2           — 阴影开关
//   3           — PCF 半径（0 / 3x3 / 5x5 / 7x7）
//   4           — 光源绕行动画开关
//   +/-         — 阴影偏移缩放
//   WASD+空格/Shift+鼠标 — 移动视角
//   R           — 热重载着色器
//   ESC         — 退出
//
//   建议实验顺序：先只开阴影（按 1 关法线）→ 只开法线（按 2 关阴影再按 1 开）
//   → 两个都开。三步下来最能体会"叠加"的意义。
// =============================================================================

#include "Camera.h"
#include "Debug.h"
#include "Framebuffer.h"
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
#include <vector>

namespace {

constexpr int kShadowSize = 1024;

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
    std::fprintf(stderr, "[L28] 找不到 assets 目录（当前目录: %s）\n",
                 fs::current_path().string().c_str());
    return "assets";
}

struct SceneObject {
    glm::mat4 model;
    float     uvScale;
    const gfx::Mesh* mesh;
};

}  // namespace

int main() {
    gfx::Window window({"L28 — 法线贴图 + 阴影（组合）", 1280, 720});
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    const std::string assets = findAssetsRoot();

    gfx::Shader depthShader(assets + "/shaders/shadow_depth.vert",
                           assets + "/shaders/shadow_depth.frag");
    gfx::Shader sceneShader(assets + "/shaders/combined.vert",
                           assets + "/shaders/combined.frag");
    gfx::Shader lampShader(assets + "/shaders/flat.vert",
                          assets + "/shaders/flat.frag");
    if (!depthShader.valid() || !sceneShader.valid() || !lampShader.valid()) {
        return 1;
    }

    gfx::TexturePtr shadowMap = gfx::Texture::createEmpty2D(
        kShadowSize, kShadowSize, GL_DEPTH_COMPONENT24,
        GL_DEPTH_COMPONENT, GL_FLOAT);
    if (!shadowMap) return 1;
    {
        shadowMap->bind(0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
        const float border[4] = {1.0f, 1.0f, 1.0f, 1.0f};
        glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, border);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }

    gfx::Framebuffer shadowFBO(kShadowSize, kShadowSize);
    shadowFBO.bind();
    shadowFBO.attachDepthTexture(shadowMap);
    if (!shadowFBO.checkComplete("L28.shadow_fbo")) return 1;
    shadowFBO.unbind();

    // 数据贴图一律 srgb=false。
    gfx::TexturePtr normalTex =
        gfx::Texture::loadFromFile(assets + "/textures/texgen/normal.png", false);
    gfx::TexturePtr heightTex =
        gfx::Texture::loadFromFile(assets + "/textures/texgen/height.png", false);
    if (!normalTex || !heightTex) return 1;

    // 用带切线的几何：quad 已经是右手 TBN，cube/sphere 也都提供切线。
    gfx::Mesh ground(gfx::geometry::quad(1.0f), "L28.ground");
    gfx::Mesh wall(gfx::geometry::quad(1.0f), "L28.wall");
    gfx::Mesh box(gfx::geometry::cube(1.0f), "L28.box");
    gfx::Mesh ball(gfx::geometry::sphere(0.6f, 64, 32), "L28.ball");
    gfx::Mesh lamp(gfx::geometry::sphere(0.08f, 16, 8), "L28.lamp");

    gfx::Camera camera(glm::vec3(0.0f, 1.6f, 5.5f), glm::vec3(0.0f, 1.0f, 0.0f),
                      -90.0f, -12.0f);
    camera.setMovementSpeed(4.0f);

    bool  useNormal = true;   // 1
    bool  useShadow = true;   // 2
    int   pcfRadius = 1;      // 3
    bool  animate   = true;   // 4
    float biasScale = 1.0f;   // +/-
    float lightAngle = 0.7f;

    window.setKeyCallback([&](int key, int, int action, int) {
        if (action != GLFW_PRESS) return;
        if (key == GLFW_KEY_ESCAPE) glfwSetWindowShouldClose(window.handle(), GLFW_TRUE);
        if (key == GLFW_KEY_1) {
            useNormal = !useNormal;
            std::printf("[L28] 法线贴图: %s\n", useNormal ? "开（小尺度凹凸）" : "关");
        }
        if (key == GLFW_KEY_2) {
            useShadow = !useShadow;
            std::printf("[L28] 阴影: %s\n", useShadow ? "开（大尺度遮挡）" : "关");
        }
        if (key == GLFW_KEY_3) {
            pcfRadius = (pcfRadius + 1) % 4;
            std::printf("[L28] PCF 半径 = %d（%dx%d）\n",
                        pcfRadius, pcfRadius * 2 + 1, pcfRadius * 2 + 1);
        }
        if (key == GLFW_KEY_4) {
            animate = !animate;
            std::printf("[L28] 光源绕行: %s\n", animate ? "开" : "停");
        }
        if (key == GLFW_KEY_EQUAL || key == GLFW_KEY_KP_ADD) {
            biasScale = glm::min(biasScale + 0.5f, 12.0f);
            std::printf("[L28] 偏移缩放 = %.1f\n", biasScale);
        }
        if (key == GLFW_KEY_MINUS || key == GLFW_KEY_KP_SUBTRACT) {
            biasScale = glm::max(biasScale - 0.5f, 0.0f);
            std::printf("[L28] 偏移缩放 = %.1f\n", biasScale);
        }
        if (key == GLFW_KEY_R) {
            const bool a = depthShader.tryHotReload();
            const bool b = sceneShader.tryHotReload();
            std::printf("[L28] 热重载: depth=%s scene=%s\n",
                        a ? "ok" : "-", b ? "ok" : "-");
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

    const glm::vec3 lightColor(1.0f, 0.96f, 0.88f);

    window.setFrameCallback([&](float dt) {
        gfx::Camera::Movement m = gfx::Camera::Movement::None;
        if (window.isKeyDown(GLFW_KEY_W)) m |= gfx::Camera::Movement::Forward;
        if (window.isKeyDown(GLFW_KEY_S)) m |= gfx::Camera::Movement::Back;
        if (window.isKeyDown(GLFW_KEY_A)) m |= gfx::Camera::Movement::Left;
        if (window.isKeyDown(GLFW_KEY_D)) m |= gfx::Camera::Movement::Right;
        if (window.isKeyDown(GLFW_KEY_SPACE))      m |= gfx::Camera::Movement::Up;
        if (window.isKeyDown(GLFW_KEY_LEFT_SHIFT)) m |= gfx::Camera::Movement::Down;
        camera.processKeyboard(m, dt);

        if (animate) lightAngle += dt * 0.35f;
        const glm::vec3 lightDir = glm::normalize(
            glm::vec3(std::cos(lightAngle) * 0.7f, -0.8f,
                      std::sin(lightAngle) * 0.7f));
        const glm::vec3 lightEye = -lightDir * 10.0f;

        const glm::mat4 lightProj = glm::ortho(-7.0f, 7.0f, -7.0f, 7.0f, 1.0f, 25.0f);
        const glm::mat4 lightView = glm::lookAt(lightEye, glm::vec3(0.0f),
                                                glm::vec3(0.0f, 1.0f, 0.0f));
        const glm::mat4 lightSpace = lightProj * lightView;

        // --- 场景清单 --------------------------------------------------------
        const float t = static_cast<float>(glfwGetTime());
        std::vector<SceneObject> objects;
        // 地面：把 quad 转平铺在 XZ 平面。
        {
            glm::mat4 mm = glm::rotate(glm::mat4(1.0f), glm::radians(-90.0f),
                                       glm::vec3(1.0f, 0.0f, 0.0f));
            mm = glm::scale(mm, glm::vec3(14.0f, 14.0f, 1.0f));
            objects.push_back({mm, 6.0f, &ground});
        }
        // 背景墙：立在地面后方。
        {
            glm::mat4 mm = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 3.0f, -5.0f));
            mm = glm::scale(mm, glm::vec3(14.0f, 7.0f, 1.0f));
            objects.push_back({mm, 5.0f, &wall});
        }
        {
            glm::mat4 mm = glm::translate(glm::mat4(1.0f), glm::vec3(-2.2f, 0.8f, 0.5f));
            mm = glm::rotate(mm, t * 0.4f, glm::vec3(0.2f, 1.0f, 0.1f));
            mm = glm::scale(mm, glm::vec3(1.4f));
            objects.push_back({mm, 1.0f, &box});
        }
        {
            glm::mat4 mm = glm::translate(
                glm::mat4(1.0f),
                glm::vec3(1.8f, 1.0f + std::sin(t * 0.8f) * 0.4f, 1.0f));
            objects.push_back({mm, 2.0f, &ball});
        }

        // =====================================================================
        // Pass 1：深度
        // =====================================================================
        gfx::pushDebugGroup("L28.depth_pass");
        shadowFBO.bind();
        glClear(GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        depthShader.use();
        depthShader.setMat4("uLightSpaceMatrix", lightSpace);
        for (const auto& o : objects) {
            depthShader.setMat4("uModel", o.model);
            o.mesh->draw();
        }
        shadowFBO.unbind();
        gfx::popDebugGroup();

        // =====================================================================
        // Pass 2：着色（法线贴图 + 阴影）
        // =====================================================================
        glViewport(0, 0, window.width(), window.height());
        glClearColor(0.03f, 0.035f, 0.05f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);

        gfx::pushDebugGroup("L28.scene_pass");
        sceneShader.use();
        sceneShader.setMat4("uView", camera.viewMatrix());
        sceneShader.setMat4("uProjection", camera.projectionMatrix(window.aspect()));
        sceneShader.setMat4("uLightSpaceMatrix", lightSpace);
        sceneShader.setVec3("uLightDir", -lightDir);
        sceneShader.setVec3("uLightColor", lightColor);
        sceneShader.setVec3("uViewPos", camera.position());
        sceneShader.setBool("uUseNormalMap", useNormal);
        sceneShader.setBool("uUseShadow", useShadow);
        sceneShader.setInt("uPCFRadius", pcfRadius);
        sceneShader.setFloat("uBiasScale", biasScale);
        sceneShader.setInt("uNormalMap", 0);
        sceneShader.setInt("uHeightMap", 1);
        sceneShader.setInt("uShadowMap", 2);
        normalTex->bind(0);
        heightTex->bind(1);
        shadowMap->bind(2);

        for (const auto& o : objects) {
            sceneShader.setMat4("uModel", o.model);
            sceneShader.setFloat("uUVScale", o.uvScale);
            o.mesh->draw();
        }
        gfx::popDebugGroup();

        {
            lampShader.use();
            lampShader.setMat4("uView", camera.viewMatrix());
            lampShader.setMat4("uProjection", camera.projectionMatrix(window.aspect()));
            // 定向光没有真实位置，这里只是把光源球摆在"来光方向"上做指示。
            lampShader.setMat4("uModel",
                               glm::translate(glm::mat4(1.0f), lightEye * 0.6f));
            lampShader.setVec3("uColor", lightColor);
            lamp.draw();
        }
    });

    std::printf("[L28] 法线贴图=%s 阴影=%s PCF=%d\n",
                useNormal ? "开" : "关", useShadow ? "开" : "关", pcfRadius);
    std::printf("[L28] 建议实验顺序：\n");
    std::printf("      1) 按 1 关掉法线贴图 —— 只剩阴影：墙面平坦，但有大块投影。\n");
    std::printf("      2) 按 1 开法线、按 2 关阴影 —— 只剩凹凸：有质感，但没有投影。\n");
    std::printf("      3) 两个都开 —— 大尺度遮挡 + 小尺度凹凸叠加，"
                "这就是 Stage 5 的终点。\n");

    window.run();
    return 0;
}
