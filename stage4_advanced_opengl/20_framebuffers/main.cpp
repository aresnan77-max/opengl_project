// =============================================================================
// 第 20 课 — 帧缓冲（Framebuffers）与后处理
// =============================================================================
//
// 学习目标：
//   * 理解「默认帧缓冲」与「自建帧缓冲（FBO）」的区别：
//     渲染的目标不是只能是屏幕，也可以是一张**纹理**。
//   * 掌握一个完整 FBO 的三件套：颜色附件、深度/模板附件、完整性检查。
//   * 建立「多 pass 渲染」的思维模型 —— 这是后面所有高级技术
//     （阴影贴图、延迟渲染、Bloom、SSAO）的共同骨架。
//
// 原理 —— 两个 pass 的数据流：
//
//     ┌── pass 1：场景 pass ───────────────────────────┐
//     │  glBindFramebuffer(fbo)                        │
//     │  画整个 3D 场景（照常用深度测试）              │
//     │  结果不去屏幕，而是写进 colorTex 这张纹理      │
//     └────────────────────────────────────────────────┘
//                        ↓ colorTex 现在是一张普通纹理
//     ┌── pass 2：后处理 pass ─────────────────────────┐
//     │  glBindFramebuffer(0)   ← 回到屏幕             │
//     │  glDisable(GL_DEPTH_TEST)  ← 见下方说明        │
//     │  画一个铺满屏幕的 quad，片元着色器采样 colorTex │
//     │  在这里做反相/模糊/边缘检测……                  │
//     └────────────────────────────────────────────────┘
//
// 三个必须理解的细节：
//   1. 为什么需要深度附件？
//      FBO 默认只有你挂上的附件。只挂颜色纹理的话，这个 FBO 根本
//      没有深度缓冲，深度测试无从进行 —— 场景会退化成「按绘制顺序覆盖」。
//      深度值后续不需要被采样，所以用 renderbuffer（RBO）比纹理更省：
//      RBO 是「只写不采样」的优化过的附件类型。
//   2. 为什么后处理 pass 要关深度测试？
//      那个全屏 quad 的深度值是固定的 0.0（见 post.vert）。若开着深度
//      测试，第二帧起深度缓冲里还留着上一帧的值，quad 可能被判为
//      「被挡住」而整屏消失。后处理是 2D 操作，深度毫无意义 —— 直接关掉。
//   3. 窗口缩放时必须重建 FBO。
//      FBO 附件的尺寸在创建时就固定了，不会随窗口自动变化。
//      不重建的话，画面会被拉伸/只用到纹理的一角。
//
// 附带演示 —— 「渲染分辨率」与「显示分辨率」解耦：
//   FBO 的尺寸不必等于窗口尺寸。按 [ ] 调整渲染缩放比例，
//   就得到了游戏里的「渲染分辨率 / 动态分辨率」选项：
//   以 50% 分辨率渲染再放大到全屏，像素量只有 1/4，性能翻倍而画面变糊。
//
// 操作方式：
//   0..6        — 切换后处理效果
//                 0 原图 / 1 反相 / 2 灰度 / 3 锐化
//                 4 边缘检测 / 5 高斯模糊 / 6 色差+暗角
//   [ ]         — 降低 / 提高渲染分辨率缩放（0.1x ~ 1.0x）
//   P           — 开/关 后处理（关闭时直接把 FBO blit 到屏幕做对比）
//   WASD+鼠标   — 移动视角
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

#include <array>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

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
    std::fprintf(stderr, "[L20] 找不到 assets 目录（当前目录: %s）\n",
                 fs::current_path().string().c_str());
    return "assets";
}

GLuint makeCheckerTexture(int size = 64, int cell = 8) {
    std::vector<unsigned char> px(static_cast<size_t>(size) * size * 3);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const bool dark = ((x / cell) + (y / cell)) % 2 == 0;
            const size_t i = (static_cast<size_t>(y) * size + x) * 3;
            px[i + 0] = dark ? 70 : 185;
            px[i + 1] = dark ? 75 : 190;
            px[i + 2] = dark ? 95 : 195;
        }
    }
    GLuint t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, size, size, 0, GL_RGB, GL_UNSIGNED_BYTE, px.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glGenerateMipmap(GL_TEXTURE_2D);
    gfx::labelObject(GL_TEXTURE, "L20.checker", t);
    return t;
}

/// 离屏渲染目标：一个 FBO + 它持有的颜色纹理。
/// 打包成结构体是因为窗口缩放时二者必须**同时**重建。
struct RenderTarget {
    std::unique_ptr<gfx::Framebuffer> fbo;
    gfx::TexturePtr                   color;
    int width  = 0;
    int height = 0;
};

/// 按给定尺寸新建一个「颜色纹理 + 深度模板 RBO」的离屏目标。
RenderTarget createRenderTarget(int w, int h) {
    RenderTarget rt;
    rt.width  = w;
    rt.height = h;
    rt.fbo    = std::make_unique<gfx::Framebuffer>(w, h);

    // 颜色附件用**纹理**，因为 pass 2 要采样它。
    rt.color = gfx::Texture::createEmpty2D(w, h, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE);

    // 挂附件时 FBO 必须处于绑定状态。
    rt.fbo->bind();
    rt.fbo->attachColor(rt.color);
    // 深度附件用 RBO：只需要参与深度测试，不需要被采样，
    // 驱动可以为这种「只写」用途选更紧凑的内部布局。
    rt.fbo->attachDepthStencil();
    rt.fbo->checkComplete("L20.sceneFBO");
    rt.fbo->unbind();
    return rt;
}

}  // namespace

int main() {
    gfx::Window window({"L20 — 帧缓冲与后处理", 1280, 720});
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    const std::string assets = findAssetsRoot();

    gfx::Shader scene(assets + "/shaders/lit.vert",  assets + "/shaders/lit.frag");
    gfx::Shader post (assets + "/shaders/post.vert", assets + "/shaders/post.frag");
    if (!scene.valid() || !post.valid()) return 1;

    gfx::Mesh cube(gfx::geometry::cube(1.0f), "L20.cube");
    gfx::Mesh floorMesh(gfx::geometry::plane(24.0f, 24.0f, 1, 1), "L20.floor");
    gfx::Mesh sphere(gfx::geometry::sphere(1.0f, 32, 16), "L20.sphere");
    // 后处理用的全屏 quad：跨度 2.0 → 顶点正好落在 NDC 的 [-1,1]。
    gfx::Mesh screenQuad(gfx::geometry::quad(2.0f), "L20.screenQuad");

    const GLuint checker = makeCheckerTexture();
    const glm::vec3 lightDir(-0.35f, -1.0f, -0.45f);

    auto applySceneUniforms = [&] {
        scene.use();
        scene.setInt("uTex", 0);
        scene.setVec3("uLightDir", lightDir);
    };
    auto applyPostUniforms = [&] {
        post.use();
        post.setInt("uScene", 0);
    };
    applySceneUniforms();
    applyPostUniforms();

    gfx::Camera camera(glm::vec3(0.0f, 2.2f, 8.0f), glm::vec3(0.0f, 1.0f, 0.0f),
                      -90.0f, -10.0f);
    camera.setMovementSpeed(5.0f);

    // --- 本课的开关 ---------------------------------------------------------
    int   effect     = 0;      // 0..6
    float renderScale= 1.0f;   // [ ]
    bool  postEnabled= true;   // P

    const char* effectNames[] = {
        "0 原图", "1 反相", "2 灰度", "3 锐化",
        "4 边缘检测", "5 高斯模糊", "6 色差+暗角",
    };

    // 首个离屏目标按当前窗口尺寸创建。
    RenderTarget rt = createRenderTarget(window.width(), window.height());

    // FBO 的尺寸不随窗口自动变化，必须在这两种情况下重建：
    // （1）窗口被缩放；（2）用户调整了渲染缩放比例。
    auto rebuildTarget = [&] {
        const int w = glm::max(1, static_cast<int>(window.width()  * renderScale));
        const int h = glm::max(1, static_cast<int>(window.height() * renderScale));
        if (w == rt.width && h == rt.height) return;
        rt = createRenderTarget(w, h);
        std::printf("[L20] 离屏目标重建为 %dx%d（缩放 %.2fx，窗口 %dx%d）\n",
                    w, h, renderScale, window.width(), window.height());
    };

    window.setResizeCallback([&](int, int) { rebuildTarget(); });

    window.setKeyCallback([&](int key, int, int action, int) {
        if (action != GLFW_PRESS) return;
        if (key == GLFW_KEY_ESCAPE) glfwSetWindowShouldClose(window.handle(), GLFW_TRUE);
        if (key >= GLFW_KEY_0 && key <= GLFW_KEY_6) {
            effect = key - GLFW_KEY_0;
            std::printf("[L20] 后处理效果: %s\n", effectNames[effect]);
        }
        if (key == GLFW_KEY_LEFT_BRACKET) {
            renderScale = glm::max(0.1f, renderScale - 0.1f);
            rebuildTarget();
        }
        if (key == GLFW_KEY_RIGHT_BRACKET) {
            renderScale = glm::min(1.0f, renderScale + 0.1f);
            rebuildTarget();
        }
        if (key == GLFW_KEY_P) {
            postEnabled = !postEnabled;
            std::printf("[L20] 后处理 pass: %s\n",
                        postEnabled ? "开" : "关（直接 blit 原始离屏结果）");
        }
        if (key == GLFW_KEY_R) {
            const bool a = scene.tryHotReload();
            const bool b = post.tryHotReload();
            if (a) applySceneUniforms();
            if (b) applyPostUniforms();
            std::printf("[L20] 热重载: scene=%s post=%s\n", a ? "ok" : "-", b ? "ok" : "-");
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

    const std::array<glm::vec3, 5> cubePos = {{
        {-3.0f, 0.5f, -1.0f}, {-1.0f, 0.5f,  1.5f}, { 1.2f, 0.5f, -2.0f},
        { 3.0f, 0.5f,  0.5f}, { 0.2f, 0.5f, -4.0f},
    }};

    window.setFrameCallback([&](float dt) {
        gfx::Camera::Movement m = gfx::Camera::Movement::None;
        if (window.isKeyDown(GLFW_KEY_W)) m |= gfx::Camera::Movement::Forward;
        if (window.isKeyDown(GLFW_KEY_S)) m |= gfx::Camera::Movement::Back;
        if (window.isKeyDown(GLFW_KEY_A)) m |= gfx::Camera::Movement::Left;
        if (window.isKeyDown(GLFW_KEY_D)) m |= gfx::Camera::Movement::Right;
        camera.processKeyboard(m, dt);

        const float t = static_cast<float>(glfwGetTime());

        // =====================================================================
        // Pass 1 —— 场景 pass：渲染进离屏纹理
        // =====================================================================
        gfx::pushDebugGroup("L20.pass1_scene");
        // bind() 同时把视口设成 FBO 的尺寸 —— 渲染缩放正是靠这一步生效的。
        rt.fbo->bind();

        glEnable(GL_DEPTH_TEST);
        glClearColor(0.06f, 0.07f, 0.10f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        scene.use();
        scene.setMat4("uView", camera.viewMatrix());
        // 注意宽高比要用**离屏目标**的，而不是窗口的。
        // 二者比例相同时看不出差别，但写成前者才是正确的。
        scene.setMat4("uProjection",
                      camera.projectionMatrix(static_cast<float>(rt.width) / rt.height));
        scene.setVec3("uViewPos", camera.position());

        // 地板
        scene.setBool("uHasTexture", true);
        scene.setFloat("uUVScale", 10.0f);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, checker);
        scene.setMat4("uModel", glm::mat4(1.0f));
        floorMesh.draw();

        // 一圈旋转的立方体
        scene.setBool("uHasTexture", false);
        scene.setFloat("uUVScale", 1.0f);
        for (size_t i = 0; i < cubePos.size(); ++i) {
            glm::mat4 model = glm::translate(glm::mat4(1.0f), cubePos[i]);
            model = glm::rotate(model, t * 0.5f + static_cast<float>(i),
                                glm::vec3(0.3f, 1.0f, 0.2f));
            scene.setMat4("uModel", model);
            scene.setVec3("uColor",
                          glm::vec3(0.85f, 0.35f + 0.12f * static_cast<float>(i), 0.35f));
            cube.draw();
        }

        // 中央一个球，便于观察边缘检测/模糊在曲面上的表现
        {
            glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 1.4f, 0.0f));
            model = glm::scale(model, glm::vec3(0.9f));
            scene.setMat4("uModel", model);
            scene.setVec3("uColor", glm::vec3(0.4f, 0.7f, 0.95f));
            sphere.draw();
        }

        rt.fbo->unbind();
        gfx::popDebugGroup();

        // =====================================================================
        // Pass 2 —— 后处理 pass：把离屏纹理画到屏幕
        // =====================================================================
        // unbind() 只切回了默认帧缓冲，**没有**恢复视口。
        // 上一 pass 把视口设成了 FBO 尺寸，这里必须改回窗口尺寸，
        // 否则渲染缩放 < 1 时画面只会占据窗口左下角一小块。
        glViewport(0, 0, window.width(), window.height());

        if (!postEnabled) {
            // 对照组：绕过后处理着色器，直接把离屏颜色缓冲整块拷到屏幕。
            // blit 是纯粹的像素搬运，不经过着色器，适合做「原图」对比。
            rt.fbo->blitToScreen(rt.width, rt.height);
            return;
        }

        gfx::pushDebugGroup("L20.pass2_post");
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        // 全屏 quad 是 2D 操作：深度测试只会带来麻烦（见文件头细节 2）。
        glDisable(GL_DEPTH_TEST);

        post.use();
        post.setInt("uEffect", effect);
        // 卷积必须知道「一个纹素有多大」，否则效果强度会随分辨率漂移。
        post.setVec2("uTexelSize", glm::vec2(1.0f / rt.width, 1.0f / rt.height));
        post.setFloat("uTime", t);
        rt.color->bind(0);
        screenQuad.draw();

        glEnable(GL_DEPTH_TEST);
        gfx::popDebugGroup();
    });

    window.run();
    glDeleteTextures(1, &checker);
    return 0;
}
