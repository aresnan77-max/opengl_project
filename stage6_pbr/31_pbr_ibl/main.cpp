// =============================================================================
// 第 31 课 — PBR + IBL：把整个环境当作光源
// =============================================================================
//
// 学习目标：
//   * 理解为什么 L30 的金属球"缺了点什么"：真实物体不仅被几个点光源照亮，
//     还被整个环境（天空/墙壁）照亮。IBL（基于图像的光照）就是把一张
//     环境立方体贴图当成无数方向光的集合。
//   * 掌握 IBL 的三张预计算贴图，以及它们各自解决方程的哪一部分：
//       1) 辐照度图（irradiance）   —— 间接漫反射，半球余弦卷积，小而糊。
//       2) 预滤波环境图（prefilter）—— 间接镜面的"环境色"，按粗糙度存进 mip。
//       3) BRDF 积分 LUT           —— 间接镜面的"BRDF 权重"，与环境无关的通用表。
//   * 理解 split-sum 近似：把镜面 IBL 积分拆成 (预滤波色) × (BRDF LUT)，
//     使其能在实时中查表完成。
//
// -----------------------------------------------------------------------------
// 预计算管线（都在启动时跑一次，用裸 GL 逐面渲染立方体贴图）
// -----------------------------------------------------------------------------
//   环境 cubemap（这里直接用 L21 的天空盒 6 面图，并生成 mipmap）
//        │  半球余弦卷积
//        ├──► 辐照度 cubemap (32²)
//        │  GGX 重要性采样，逐 mip 用不同粗糙度
//        ├──► 预滤波 cubemap (128²，5 个 mip)
//        └──► BRDF LUT (512² 的 2D RG 图，只需算一次，任何环境通用)
//   注：教学用的天空盒是 LDR PNG（非 HDR），亮度范围有限，
//       金属反射不如真正的 HDR 环境震撼，但整条管线完全一致。
//
// 操作方式：
//   1           — IBL 开关（关掉退回常量环境光，直接对比 L30 的效果）
//   2           — 背景天空盒开关
//   鼠标 + WASD  — 移动视角，滚轮缩放
//   R           — 热重载主着色器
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

#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

namespace {

constexpr int kRows = 7, kCols = 7;
constexpr float kSpace = 2.5f;
constexpr int kIrradianceSize = 32;
constexpr int kPrefilterSize  = 128;
constexpr int kPrefilterMips  = 5;
constexpr int kBrdfSize       = 512;

std::string findAssetsRoot() {
    namespace fs = std::filesystem;
    fs::path dir = fs::current_path();
    for (int i = 0; i < 6; ++i) {
        const fs::path candidate = dir / "assets";
        if (fs::exists(candidate) && fs::is_directory(candidate)) return candidate.string();
        if (!dir.has_parent_path()) break;
        dir = dir.parent_path();
    }
    std::fprintf(stderr, "[L31] 找不到 assets 目录\n");
    return "assets";
}

// 6 个面的 lookAt（约定顺序 +X,-X,+Y,-Y,+Z,-Z）。
std::array<glm::mat4, 6> captureViews() {
    const glm::vec3 o(0.0f);
    return {{
        glm::lookAt(o, glm::vec3( 1, 0, 0), glm::vec3(0, -1, 0)),
        glm::lookAt(o, glm::vec3(-1, 0, 0), glm::vec3(0, -1, 0)),
        glm::lookAt(o, glm::vec3( 0, 1, 0), glm::vec3(0, 0, 1)),
        glm::lookAt(o, glm::vec3( 0,-1, 0), glm::vec3(0, 0, -1)),
        glm::lookAt(o, glm::vec3( 0, 0, 1), glm::vec3(0, -1, 0)),
        glm::lookAt(o, glm::vec3( 0, 0,-1), glm::vec3(0, -1, 0)),
    }};
}

GLuint newColorCubemap(int size, bool mipmaps) {
    GLuint id = 0;
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_CUBE_MAP, id);
    for (int i = 0; i < 6; ++i)
        glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, 0, GL_RGB16F,
                     size, size, 0, GL_RGB, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER,
                    mipmaps ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    if (mipmaps) glGenerateMipmap(GL_TEXTURE_CUBE_MAP);  // 分配 mip 存储
    return id;
}

}  // namespace

int main() {
    gfx::Window window({"L31 — PBR + IBL（基于图像的光照）", 1280, 720});
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    const std::string assets = findAssetsRoot();
    const std::string sh = assets + "/shaders/";

    gfx::Shader pbr(sh + "pbr.vert", sh + "pbr_ibl.frag");
    gfx::Shader eqShader(sh + "cubemap.vert", sh + "irradiance_convolution.frag");
    gfx::Shader prefilterShader(sh + "cubemap.vert", sh + "prefilter.frag");
    gfx::Shader brdfShader(sh + "brdf_lut.vert", sh + "brdf_lut.frag");
    gfx::Shader skybox(sh + "skybox.vert", sh + "skybox.frag");
    gfx::Shader lampShader(sh + "flat.vert", sh + "flat.frag");
    if (!pbr.valid() || !eqShader.valid() || !prefilterShader.valid() ||
        !brdfShader.valid() || !skybox.valid() || !lampShader.valid()) {
        return 1;
    }

    gfx::Mesh cube(gfx::geometry::cube(1.0f), "L31.cube");
    gfx::Mesh ball(gfx::geometry::sphere(1.0f, 64, 32), "L31.ball");
    gfx::Mesh lamp(gfx::geometry::sphere(0.15f, 16, 8), "L31.lamp");
    gfx::Mesh fsTri(gfx::geometry::fullscreenTriangle(), "L31.fsTri");

    // 环境立方体贴图：直接复用天空盒 6 面图，并补上 mipmap 供预滤波采样。
    const std::string faces[6] = {"px.png", "nx.png", "py.png",
                                  "ny.png", "pz.png", "nz.png"};
    gfx::TexturePtr envMap = gfx::Texture::loadCubemap(assets + "/textures/skybox", faces);
    if (!envMap) return 1;
    glBindTexture(GL_TEXTURE_CUBE_MAP, envMap->id());
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glGenerateMipmap(GL_TEXTURE_CUBE_MAP);

    // =========================================================================
    // IBL 预计算（裸 GL：一个 FBO + 一个深度 RBO，逐面渲染立方体贴图）
    // =========================================================================
    GLuint captureFBO = 0, captureRBO = 0;
    glGenFramebuffers(1, &captureFBO);
    glGenRenderbuffers(1, &captureRBO);

    const glm::mat4 captureProj = glm::perspective(glm::radians(90.0f), 1.0f, 0.1f, 10.0f);
    const auto views = captureViews();

    const GLuint irradianceMap = newColorCubemap(kIrradianceSize, false);
    const GLuint prefilterMap  = newColorCubemap(kPrefilterSize, true);

    gfx::pushDebugGroup("L31.ibl_precompute");

    // --- 1) 辐照度卷积 ---
    glBindFramebuffer(GL_FRAMEBUFFER, captureFBO);
    glBindRenderbuffer(GL_RENDERBUFFER, captureRBO);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24,
                          kIrradianceSize, kIrradianceSize);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                              GL_RENDERBUFFER, captureRBO);
    eqShader.use();
    eqShader.setInt("uEnvMap", 0);
    eqShader.setMat4("uProjection", captureProj);
    envMap->bind(0);
    glViewport(0, 0, kIrradianceSize, kIrradianceSize);
    for (int i = 0; i < 6; ++i) {
        eqShader.setMat4("uView", views[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                               GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, irradianceMap, 0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        cube.draw();
    }

    // --- 2) 预滤波：逐 mip 用递增的粗糙度 ---
    prefilterShader.use();
    prefilterShader.setInt("uEnvMap", 0);
    prefilterShader.setMat4("uProjection", captureProj);
    envMap->bind(0);
    for (int mip = 0; mip < kPrefilterMips; ++mip) {
        const int mipW = static_cast<int>(kPrefilterSize * std::pow(0.5, mip));
        glBindRenderbuffer(GL_RENDERBUFFER, captureRBO);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, mipW, mipW);
        glViewport(0, 0, mipW, mipW);
        const float roughness = static_cast<float>(mip) / (kPrefilterMips - 1);
        prefilterShader.setFloat("uRoughness", roughness);
        for (int i = 0; i < 6; ++i) {
            prefilterShader.setMat4("uView", views[i]);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                   GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, prefilterMap, mip);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            cube.draw();
        }
    }

    // --- 3) BRDF LUT（全屏三角形，一张 2D RG16F 图）---
    GLuint brdfLUT = 0;
    glGenTextures(1, &brdfLUT);
    glBindTexture(GL_TEXTURE_2D, brdfLUT);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RG16F, kBrdfSize, kBrdfSize, 0, GL_RG, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindRenderbuffer(GL_RENDERBUFFER, captureRBO);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, kBrdfSize, kBrdfSize);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, brdfLUT, 0);
    glViewport(0, 0, kBrdfSize, kBrdfSize);
    brdfShader.use();
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    fsTri.draw();

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    gfx::popDebugGroup();
    std::printf("[L31] IBL 预计算完成：辐照度 %d²，预滤波 %d²×%d mip，BRDF LUT %d²\n",
                kIrradianceSize, kPrefilterSize, kPrefilterMips, kBrdfSize);

    // =========================================================================
    // 运行时
    // =========================================================================
    gfx::Camera camera(glm::vec3(0.0f, 0.0f, 18.0f), glm::vec3(0.0f, 1.0f, 0.0f),
                      -90.0f, 0.0f);
    camera.setMovementSpeed(8.0f);

    const std::array<glm::vec3, 4> lightPos = {{
        {-10.0f, 10.0f, 10.0f}, {10.0f, 10.0f, 10.0f},
        {-10.0f, -10.0f, 10.0f}, {10.0f, -10.0f, 10.0f},
    }};
    const glm::vec3 lightColor(200.0f);
    const glm::vec3 albedo(0.5f, 0.0f, 0.0f);

    bool useIBL = true;
    bool showBg = true;

    window.setKeyCallback([&](int key, int, int action, int) {
        if (action != GLFW_PRESS) return;
        if (key == GLFW_KEY_ESCAPE) glfwSetWindowShouldClose(window.handle(), GLFW_TRUE);
        if (key == GLFW_KEY_1) {
            useIBL = !useIBL;
            std::printf("[L31] IBL: %s\n", useIBL ? "开（环境照明）" : "关（常量环境光）");
        }
        if (key == GLFW_KEY_2) { showBg = !showBg; std::printf("[L31] 背景: %s\n", showBg ? "天空盒" : "纯色"); }
        if (key == GLFW_KEY_R) std::printf("[L31] 热重载: %s\n", pbr.tryHotReload() ? "ok" : "-");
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

    glEnable(GL_DEPTH_TEST);

    window.setFrameCallback([&](float dt) {
        gfx::Camera::Movement m = gfx::Camera::Movement::None;
        if (window.isKeyDown(GLFW_KEY_W)) m |= gfx::Camera::Movement::Forward;
        if (window.isKeyDown(GLFW_KEY_S)) m |= gfx::Camera::Movement::Back;
        if (window.isKeyDown(GLFW_KEY_A)) m |= gfx::Camera::Movement::Left;
        if (window.isKeyDown(GLFW_KEY_D)) m |= gfx::Camera::Movement::Right;
        camera.processKeyboard(m, dt);

        glViewport(0, 0, window.width(), window.height());
        glClearColor(0.02f, 0.02f, 0.03f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        const glm::mat4 view = camera.viewMatrix();
        const glm::mat4 proj = camera.projectionMatrix(window.aspect());

        gfx::pushDebugGroup("L31.grid");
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
        pbr.setBool("uUseIBL", useIBL);
        pbr.setFloat("uMaxReflectionLod", static_cast<float>(kPrefilterMips - 1));
        pbr.setInt("uIrradianceMap", 0);
        pbr.setInt("uPrefilterMap", 1);
        pbr.setInt("uBrdfLUT", 2);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_CUBE_MAP, irradianceMap);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_CUBE_MAP, prefilterMap);
        glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, brdfLUT);

        for (int row = 0; row < kRows; ++row) {
            pbr.setFloat("uMetallic", static_cast<float>(row) / (kRows - 1));
            for (int col = 0; col < kCols; ++col) {
                pbr.setFloat("uRoughness",
                             glm::clamp(static_cast<float>(col) / (kCols - 1), 0.05f, 1.0f));
                glm::vec3 pos((col - (kCols - 1) / 2.0f) * kSpace,
                              (row - (kRows - 1) / 2.0f) * kSpace, 0.0f);
                pbr.setMat4("uModel", glm::translate(glm::mat4(1.0f), pos));
                ball.draw();
            }
        }
        gfx::popDebugGroup();

        // 光源指示球。
        lampShader.use();
        lampShader.setMat4("uView", view);
        lampShader.setMat4("uProjection", proj);
        for (int i = 0; i < 4; ++i) {
            lampShader.setMat4("uModel", glm::translate(glm::mat4(1.0f), lightPos[i]));
            lampShader.setVec3("uColor", glm::vec3(1.0f));
            lamp.draw();
        }

        // 背景天空盒（最后画，深度 LEQUAL）。
        if (showBg) {
            glDepthFunc(GL_LEQUAL);
            skybox.use();
            skybox.setMat4("uView", glm::mat4(glm::mat3(view)));  // 剥离平移
            skybox.setMat4("uProjection", proj);
            skybox.setInt("uSkybox", 0);
            envMap->bind(0);
            cube.draw();
            glDepthFunc(GL_LESS);
        }
    });

    std::printf("[L31] 按 1 切换 IBL 开/关，直接对比 L30 的常量环境光。\n");
    window.run();

    glDeleteTextures(1, &irradianceMap);
    glDeleteTextures(1, &prefilterMap);
    glDeleteTextures(1, &brdfLUT);
    glDeleteFramebuffers(1, &captureFBO);
    glDeleteRenderbuffers(1, &captureRBO);
    return 0;
}
