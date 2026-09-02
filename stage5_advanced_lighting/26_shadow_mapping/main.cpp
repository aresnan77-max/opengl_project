// =============================================================================
// 第 26 课 — 阴影贴图（Shadow Mapping）：定向光 + 偏移 + PCF
// =============================================================================
//
// 学习目标：
//   * 掌握阴影贴图的两趟结构：先站在光源画深度，再在主 pass 里查表比较。
//   * 亲手制造并消除 shadow acne，理解固定偏移与斜率偏移的取舍。
//   * 亲眼看到 peter-panning（阴影脱离物体）是偏移过大的代价。
//   * 用 PCF 把硬边阴影柔化，理解「多次比较取平均」而非「模糊深度图」。
//   * 理解光源正交投影范围如何决定阴影的覆盖面与清晰度。
//
// -----------------------------------------------------------------------------
// 两趟结构
// -----------------------------------------------------------------------------
//   Pass 1（深度）：视口切到深度图尺寸，绑定只有深度附件的 FBO，
//                   用 lightSpaceMatrix 当 view*proj 把场景画一遍。
//                   得到「从光看过去，每个方向最近的表面有多远」。
//   Pass 2（着色）：恢复屏幕视口，正常渲染。每个片元把自己也变到光空间，
//                   拿 (x,y) 查深度图，比 z 大就说明被挡住 → 在阴影里。
//
// 深度图为什么必须用 GL_DEPTH_COMPONENT 纹理而不是渲染缓冲：
//   渲染缓冲不能被采样。阴影贴图的整个意义就在于「之后要采样它」。
//
// -----------------------------------------------------------------------------
// 三个必须亲手体验的现象
// -----------------------------------------------------------------------------
//   1. shadow acne（按 1 关掉偏移）：地面上出现密集条纹。
//      根因是深度图分辨率有限，一个纹素覆盖的区域共用一个深度值。
//   2. peter-panning（按 +/- 把偏移调很大）：阴影和物体底部脱开，
//      物体看起来在悬空。偏移是把「阴影投射者」整体推远造成的。
//   3. 走出光源正交范围（往远处走）：一旦超出，阴影直接消失。
//      这就是真实引擎必须做 CSM（级联阴影）的原因。
//
// -----------------------------------------------------------------------------
// 常见陷阱
// -----------------------------------------------------------------------------
//   1. 深度 FBO 没有 glDrawBuffer(GL_NONE) → GL_FRAMEBUFFER_INCOMPLETE_DRAW_BUFFER。
//      本项目已在 Framebuffer::attachDepthTexture 里处理。
//   2. 忘了在 Pass 1 之前 glViewport 到深度图尺寸 → 深度图只有左下角有内容。
//      注意 Framebuffer::bind() 已顺带做了这件事，但 unbind() **不会恢复**，
//      所以 Pass 2 之前必须手动把视口设回窗口尺寸。
//   3. 忘了 glClear(GL_DEPTH_BUFFER_BIT) → 上一帧的深度残留，阴影闪烁。
//   4. 深度纹理默认 GL_CLAMP_TO_EDGE → 光锥外围采到边缘深度，出现假阴影。
//      改成 GL_CLAMP_TO_BORDER 且边框值为 1.0（= 最远），才是「无遮挡」。
//   5. 光源方向与正交投影的 eye 位置不一致 → 阴影方向和光照方向对不上。
//      本课统一从 lightDir 推导：eye = -lightDir * distance。
//
// 操作方式：
//   1           — 偏移模式：无 / 固定 / 按斜率
//   2           — PCF 半径：0（硬阴影）/ 1（3x3）/ 2（5x5）/ 3（7x7）
//   3           — 调试视图：光照 / 阴影因子 / 光空间深度
//   4           — 深度 pass 剔除前面（对抗 acne 的第三种办法）
//   5           — 光源绕行动画开关
//   6           — 深度图预览小窗口开关
//   +/-         — 偏移量缩放
//   [ / ]       — 光源正交范围（看清覆盖面与清晰度的权衡）
//   WASD+空格/Shift+鼠标 — 移动视角
//   R           — 热重载着色器
//   ESC         — 退出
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
    std::fprintf(stderr, "[L26] 找不到 assets 目录（当前目录: %s）\n",
                 fs::current_path().string().c_str());
    return "assets";
}

const char* biasName(int m) {
    switch (m) {
        case 1:  return "固定偏移（简单，但倾斜面上不够/正对面上过量）";
        case 2:  return "斜率偏移（工程标准做法）";
        default: return "无偏移 —— 观察地面上的 shadow acne 条纹";
    }
}

const char* debugName(int d) {
    switch (d) {
        case 1:  return "阴影因子（白=全阴影，acne 在此最清楚）";
        case 2:  return "光空间深度";
        default: return "光照结果";
    }
}

// 场景里所有物体的一次性描述：两个 pass 都要遍历同一份列表，
// 用结构体存下来可以避免「两趟画的东西不一致」这类隐蔽 bug。
struct SceneObject {
    glm::mat4 model;
    bool      useTexture;
    glm::vec3 color;
    float     uvScale;
    const gfx::Mesh* mesh;
};

}  // namespace

int main() {
    gfx::Window window({"L26 — 阴影贴图（定向光 / 偏移 / PCF）", 1280, 720});
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    const std::string assets = findAssetsRoot();

    gfx::Shader depthShader(assets + "/shaders/shadow_depth.vert",
                           assets + "/shaders/shadow_depth.frag");
    gfx::Shader sceneShader(assets + "/shaders/shadow_map.vert",
                           assets + "/shaders/shadow_map.frag");
    gfx::Shader debugShader(assets + "/shaders/overlay_quad.vert",
                           assets + "/shaders/depth_view.frag");
    if (!depthShader.valid() || !sceneShader.valid() || !debugShader.valid()) {
        return 1;
    }

    // --- 阴影贴图：深度纹理 + 只挂深度附件的 FBO ----------------------------
    gfx::TexturePtr shadowMap = gfx::Texture::createEmpty2D(
        kShadowSize, kShadowSize, GL_DEPTH_COMPONENT24,
        GL_DEPTH_COMPONENT, GL_FLOAT);
    if (!shadowMap) return 1;

    // createEmpty2D 给的是 CLAMP_TO_EDGE，对阴影贴图不合适：
    // 光锥外的采样会取到边缘纹素的深度，可能凭空产生一片阴影。
    // 改成 CLAMP_TO_BORDER，边框深度设为 1.0（= 无限远 = 没有遮挡物）。
    {
        shadowMap->bind(0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
        const float border[4] = {1.0f, 1.0f, 1.0f, 1.0f};
        glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, border);
        // 深度图用 NEAREST 更能暴露分辨率问题（阴影边缘的锯齿是真实的），
        // 柔化交给 PCF 而不是硬件双线性 —— 后者会混合深度值，语义上是错的。
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }

    gfx::Framebuffer shadowFBO(kShadowSize, kShadowSize);
    shadowFBO.bind();
    shadowFBO.attachDepthTexture(shadowMap);
    if (!shadowFBO.checkComplete("L26.shadow_fbo")) return 1;
    shadowFBO.unbind();

    gfx::TexturePtr wood =
        gfx::Texture::loadFromFile(assets + "/models/cube/checker.png", true);

    // --- 几何 ---------------------------------------------------------------
    gfx::Mesh ground(gfx::geometry::plane(16.0f, 16.0f, 1, 1), "L26.ground");
    gfx::Mesh box(gfx::geometry::cube(1.0f), "L26.box");
    gfx::Mesh ball(gfx::geometry::sphere(0.55f, 48, 24), "L26.ball");
    gfx::Mesh pillar(gfx::geometry::cylinder(0.22f, 2.4f, 32), "L26.pillar");
    gfx::Mesh overlay(gfx::geometry::quad(2.0f), "L26.overlay");

    gfx::Camera camera(glm::vec3(0.0f, 3.2f, 7.5f), glm::vec3(0.0f, 1.0f, 0.0f),
                      -90.0f, -18.0f);
    camera.setMovementSpeed(4.5f);

    int   biasMode   = 2;      // 1
    int   pcfRadius  = 1;      // 2
    int   debugView  = 0;      // 3
    bool  cullFront  = false;  // 4
    bool  animate    = true;   // 5
    bool  showDepth  = true;   // 6
    float biasScale  = 1.0f;   // +/-
    float orthoHalf  = 8.0f;   // [ / ]
    float lightAngle = 0.6f;

    window.setKeyCallback([&](int key, int, int action, int) {
        if (action != GLFW_PRESS) return;
        if (key == GLFW_KEY_ESCAPE) glfwSetWindowShouldClose(window.handle(), GLFW_TRUE);
        if (key == GLFW_KEY_1) {
            biasMode = (biasMode + 1) % 3;
            std::printf("[L26] 偏移模式: %s\n", biasName(biasMode));
        }
        if (key == GLFW_KEY_2) {
            pcfRadius = (pcfRadius + 1) % 4;
            std::printf("[L26] PCF 半径 = %d（%dx%d，共 %d 次采样）\n",
                        pcfRadius, pcfRadius * 2 + 1, pcfRadius * 2 + 1,
                        (pcfRadius * 2 + 1) * (pcfRadius * 2 + 1));
        }
        if (key == GLFW_KEY_3) {
            debugView = (debugView + 1) % 3;
            std::printf("[L26] 调试视图: %s\n", debugName(debugView));
        }
        if (key == GLFW_KEY_4) {
            cullFront = !cullFront;
            std::printf("[L26] 深度 pass 剔除: %s\n",
                        cullFront ? "前面（记录背面深度，从根上避开 acne；"
                                    "但薄墙/单面几何会漏光）"
                                  : "背面（常规）");
        }
        if (key == GLFW_KEY_5) {
            animate = !animate;
            std::printf("[L26] 光源绕行: %s\n", animate ? "开" : "停");
        }
        if (key == GLFW_KEY_6) {
            showDepth = !showDepth;
            std::printf("[L26] 深度图预览: %s\n", showDepth ? "开" : "关");
        }
        if (key == GLFW_KEY_EQUAL || key == GLFW_KEY_KP_ADD) {
            biasScale = glm::min(biasScale + 0.5f, 12.0f);
            std::printf("[L26] 偏移缩放 = %.1f%s\n", biasScale,
                        biasScale > 5.0f ? "（注意阴影开始脱离物体：peter-panning）"
                                         : "");
        }
        if (key == GLFW_KEY_MINUS || key == GLFW_KEY_KP_SUBTRACT) {
            biasScale = glm::max(biasScale - 0.5f, 0.0f);
            std::printf("[L26] 偏移缩放 = %.1f\n", biasScale);
        }
        if (key == GLFW_KEY_LEFT_BRACKET) {
            orthoHalf = glm::max(orthoHalf - 1.0f, 3.0f);
            std::printf("[L26] 光源正交半宽 = %.1f（范围变小 → 阴影更清晰，"
                        "但覆盖面缩小）\n", orthoHalf);
        }
        if (key == GLFW_KEY_RIGHT_BRACKET) {
            orthoHalf = glm::min(orthoHalf + 1.0f, 24.0f);
            std::printf("[L26] 光源正交半宽 = %.1f（范围变大 → 覆盖更广，"
                        "但每纹素覆盖更多世界空间 → 阴影更糊）\n", orthoHalf);
        }
        if (key == GLFW_KEY_R) {
            const bool a = depthShader.tryHotReload();
            const bool b = sceneShader.tryHotReload();
            const bool c = debugShader.tryHotReload();
            std::printf("[L26] 热重载: depth=%s scene=%s debug=%s\n",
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

    const glm::vec3 lightColor(1.0f, 0.97f, 0.9f);

    window.setFrameCallback([&](float dt) {
        gfx::Camera::Movement m = gfx::Camera::Movement::None;
        if (window.isKeyDown(GLFW_KEY_W)) m |= gfx::Camera::Movement::Forward;
        if (window.isKeyDown(GLFW_KEY_S)) m |= gfx::Camera::Movement::Back;
        if (window.isKeyDown(GLFW_KEY_A)) m |= gfx::Camera::Movement::Left;
        if (window.isKeyDown(GLFW_KEY_D)) m |= gfx::Camera::Movement::Right;
        if (window.isKeyDown(GLFW_KEY_SPACE))      m |= gfx::Camera::Movement::Up;
        if (window.isKeyDown(GLFW_KEY_LEFT_SHIFT)) m |= gfx::Camera::Movement::Down;
        camera.processKeyboard(m, dt);

        if (animate) lightAngle += dt * 0.25f;

        // --- 光源与光空间矩阵 -------------------------------------------------
        // 定向光只有方向。为了给它一个「视图矩阵」，我们在场景外面
        // 沿反方向找一个虚拟位置 —— 位置本身不影响正交投影的结果形状，
        // 只影响 near/far 的取值范围。
        const glm::vec3 lightDir = glm::normalize(
            glm::vec3(std::cos(lightAngle) * 0.6f, -0.85f,
                      std::sin(lightAngle) * 0.6f));
        const glm::vec3 lightEye = -lightDir * 12.0f;

        // 正交投影：定向光的光线互相平行，必须用正交而不是透视。
        const glm::mat4 lightProj = glm::ortho(-orthoHalf, orthoHalf,
                                               -orthoHalf, orthoHalf,
                                               1.0f, 30.0f);
        const glm::mat4 lightView = glm::lookAt(lightEye, glm::vec3(0.0f),
                                                glm::vec3(0.0f, 1.0f, 0.0f));
        const glm::mat4 lightSpace = lightProj * lightView;

        // --- 场景清单（两趟共用同一份） -------------------------------------
        const float t = static_cast<float>(glfwGetTime());
        std::vector<SceneObject> objects;
        objects.push_back({glm::mat4(1.0f), true, glm::vec3(1.0f), 6.0f, &ground});
        {
            glm::mat4 mm = glm::translate(glm::mat4(1.0f), glm::vec3(-1.8f, 0.5f, 0.6f));
            mm = glm::rotate(mm, t * 0.4f, glm::vec3(0.2f, 1.0f, 0.1f));
            objects.push_back({mm, false, glm::vec3(0.85f, 0.45f, 0.3f), 1.0f, &box});
        }
        {
            // 悬空的球：最容易看清 peter-panning —— 阴影一旦脱开，
            // 悬空高度看起来会变。
            glm::mat4 mm = glm::translate(
                glm::mat4(1.0f),
                glm::vec3(0.9f, 1.1f + std::sin(t * 0.9f) * 0.35f, -0.4f));
            objects.push_back({mm, false, glm::vec3(0.4f, 0.65f, 0.9f), 1.0f, &ball});
        }
        {
            glm::mat4 mm = glm::translate(glm::mat4(1.0f), glm::vec3(3.0f, 1.2f, 1.4f));
            objects.push_back({mm, false, glm::vec3(0.7f, 0.72f, 0.75f), 1.0f, &pillar});
        }
        {
            // 一块斜放的板子：倾斜面是 shadow acne 最严重的地方，
            // 关掉偏移时这里的条纹最刺眼。
            glm::mat4 mm = glm::translate(glm::mat4(1.0f), glm::vec3(-3.6f, 0.9f, -2.2f));
            mm = glm::rotate(mm, glm::radians(35.0f), glm::vec3(0.0f, 0.0f, 1.0f));
            mm = glm::scale(mm, glm::vec3(2.6f, 0.12f, 2.6f));
            objects.push_back({mm, false, glm::vec3(0.55f, 0.6f, 0.5f), 1.0f, &box});
        }

        // =====================================================================
        // Pass 1：深度 —— 站在光源画一遍
        // =====================================================================
        gfx::pushDebugGroup("L26.depth_pass");
        shadowFBO.bind();   // 顺带把视口设成 1024x1024
        glClear(GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        if (cullFront) {
            // 记录背面深度：正面的自遮挡问题就不存在了。
            // 代价是薄的/单面的几何（这里的斜板、地面）会漏光。
            glEnable(GL_CULL_FACE);
            glCullFace(GL_FRONT);
        } else {
            glDisable(GL_CULL_FACE);
        }

        depthShader.use();
        depthShader.setMat4("uLightSpaceMatrix", lightSpace);
        for (const auto& o : objects) {
            depthShader.setMat4("uModel", o.model);
            o.mesh->draw();
        }
        shadowFBO.unbind();
        gfx::popDebugGroup();

        // =====================================================================
        // Pass 2：着色 —— 回到屏幕，查表比较
        // =====================================================================
        // unbind() 不会恢复视口，必须自己设回来，否则画面只占左下一角。
        glViewport(0, 0, window.width(), window.height());
        glClearColor(0.06f, 0.07f, 0.1f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        glCullFace(GL_BACK);
        glDisable(GL_CULL_FACE);   // 斜板/地面都是单面，剔除会让它们消失

        gfx::pushDebugGroup("L26.scene_pass");
        sceneShader.use();
        sceneShader.setMat4("uView", camera.viewMatrix());
        sceneShader.setMat4("uProjection", camera.projectionMatrix(window.aspect()));
        sceneShader.setMat4("uLightSpaceMatrix", lightSpace);
        // uLightDir 传的是「指向光源」的方向，和 dot(N, L) 的语义一致。
        sceneShader.setVec3("uLightDir", -lightDir);
        sceneShader.setVec3("uLightColor", lightColor);
        sceneShader.setVec3("uViewPos", camera.position());
        sceneShader.setInt("uBiasMode", biasMode);
        sceneShader.setFloat("uBiasScale", biasScale);
        sceneShader.setInt("uPCFRadius", pcfRadius);
        sceneShader.setInt("uDebugView", debugView);
        sceneShader.setInt("uShadowMap", 0);
        sceneShader.setInt("uDiffuseMap", 1);
        shadowMap->bind(0);
        if (wood) wood->bind(1);

        for (const auto& o : objects) {
            sceneShader.setMat4("uModel", o.model);
            sceneShader.setBool("uUseTexture", o.useTexture && wood != nullptr);
            sceneShader.setVec3("uObjectColor", o.color);
            sceneShader.setFloat("uUVScale", o.uvScale);
            o.mesh->draw();
        }
        gfx::popDebugGroup();

        // --- 深度图预览小窗口 -------------------------------------------------
        if (showDepth) {
            gfx::pushDebugGroup("L26.depth_preview");
            // 关深度测试，否则小窗口会被场景的深度挡掉。
            glDisable(GL_DEPTH_TEST);
            debugShader.use();
            // 预览窗放在右下角。uScale.y 乘长宽比，是为了抵消 NDC 的
            // 非等比拉伸，让 1024x1024 的深度图看起来还是正方形。
            debugShader.setVec2("uScale", glm::vec2(0.12f, 0.12f * window.aspect()));
            debugShader.setVec2("uOffset", glm::vec2(0.84f, -0.84f));
            debugShader.setBool("uLinearize", false);
            debugShader.setFloat("uNear", 1.0f);
            debugShader.setFloat("uFar", 30.0f);
            // 正交深度整体偏亮，拉一下对比度才看得出层次。
            debugShader.setFloat("uContrast", 3.0f);
            debugShader.setInt("uDepthMap", 0);
            shadowMap->bind(0);
            overlay.draw();
            gfx::popDebugGroup();
        }
    });

    std::printf("[L26] 偏移模式: %s | PCF 半径 = %d\n", biasName(biasMode), pcfRadius);
    std::printf("[L26] 关键实验：\n");
    std::printf("      · 按 1 切到「无偏移」，再按 3 切到「阴影因子」视图 —— "
                "地面上的条纹就是 shadow acne。\n");
    std::printf("      · 用 + 把偏移调到 6 以上，看悬空的球："
                "阴影会脱离物体（peter-panning）。\n");
    std::printf("      · 按 2 循环 PCF 半径，观察阴影边缘从锯齿变柔和，"
                "以及采样次数如何平方增长。\n");
    std::printf("      · 按 ] 把光源正交范围放大到 20，阴影立刻变糊 —— "
                "这就是 CSM 存在的理由。\n");
    std::printf("      · 一直往远处走，走出正交范围后阴影会消失。\n");

    window.run();
    return 0;
}
