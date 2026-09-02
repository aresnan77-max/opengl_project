// =============================================================================
// 第 32 课 — 完整贴图 PBR 材质管线（Stage 6 收官）
// =============================================================================
//
// 学习目标：
//   * 把 Stage 6 的两条主线合流成一个"生产级" PBR 物体着色路径：
//       材质 = 贴图（albedo/metallic/roughness）+ 法线贴图；
//       光照 = 直接点光源 + IBL（辐照度/预滤波/BRDF LUT）。
//   * 复习并落实 sRGB 陷阱：albedo 按 sRGB 加载，metallic/roughness/normal
//     按线性加载——这是贴图 PBR 最常见、最隐蔽的错误来源。
//   * 用 gold 与 rusted_iron 两套真实材质，直观感受"同一套光照方程 +
//     不同贴图"就能产出截然不同却都可信的表面。
//
// 结构与 L31 完全相同（同一套 IBL 预计算），唯一区别是着色 pass 换成了
// 带 TBN、从贴图取材质的 pbr_textured 着色器。预计算部分不再赘述注释。
//
// 操作方式：
//   1           — 法线贴图开关
//   2           — IBL 开关
//   3           — 背景天空盒开关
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
    std::fprintf(stderr, "[L32] 找不到 assets 目录\n");
    return "assets";
}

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
    if (mipmaps) glGenerateMipmap(GL_TEXTURE_CUBE_MAP);
    return id;
}

struct Material {
    const char*    name;
    gfx::TexturePtr albedo, metallic, roughness;
};

}  // namespace

int main() {
    gfx::Window window({"L32 — 完整贴图 PBR 材质管线", 1280, 720});
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    const std::string assets = findAssetsRoot();
    const std::string sh = assets + "/shaders/";

    gfx::Shader pbr(sh + "pbr_textured.vert", sh + "pbr_textured.frag");
    gfx::Shader eqShader(sh + "cubemap.vert", sh + "irradiance_convolution.frag");
    gfx::Shader prefilterShader(sh + "cubemap.vert", sh + "prefilter.frag");
    gfx::Shader brdfShader(sh + "brdf_lut.vert", sh + "brdf_lut.frag");
    gfx::Shader skybox(sh + "skybox.vert", sh + "skybox.frag");
    gfx::Shader lampShader(sh + "flat.vert", sh + "flat.frag");
    if (!pbr.valid() || !eqShader.valid() || !prefilterShader.valid() ||
        !brdfShader.valid() || !skybox.valid() || !lampShader.valid()) {
        return 1;
    }

    gfx::Mesh cube(gfx::geometry::cube(1.0f), "L32.cube");
    gfx::Mesh ball(gfx::geometry::sphere(1.0f, 96, 48), "L32.ball");
    gfx::Mesh lamp(gfx::geometry::sphere(0.15f, 16, 8), "L32.lamp");
    gfx::Mesh fsTri(gfx::geometry::fullscreenTriangle(), "L32.fsTri");

    // --- 材质贴图：albedo=sRGB，metallic/roughness/normal=线性 ---
    const std::string pbrDir = assets + "/textures/pbr/";
    std::array<Material, 2> materials = {{
        {"gold",
         gfx::Texture::loadFromFile(pbrDir + "gold/gold_albedo.png", true),
         gfx::Texture::loadFromFile(pbrDir + "gold/gold_metallic.png", false),
         gfx::Texture::loadFromFile(pbrDir + "gold/gold_roughness.png", false)},
        {"rusted_iron",
         gfx::Texture::loadFromFile(pbrDir + "rusted_iron/rusted_albedo.png", true),
         gfx::Texture::loadFromFile(pbrDir + "rusted_iron/rusted_metallic.png", false),
         gfx::Texture::loadFromFile(pbrDir + "rusted_iron/rusted_roughness.png", false)},
    }};
    gfx::TexturePtr normalTex =
        gfx::Texture::loadFromFile(assets + "/textures/texgen/normal.png", false);
    for (const auto& m : materials)
        if (!m.albedo || !m.metallic || !m.roughness) return 1;
    if (!normalTex) return 1;

    // --- 环境立方体贴图（复用天空盒 + mipmap）---
    const std::string faces[6] = {"px.png", "nx.png", "py.png",
                                  "ny.png", "pz.png", "nz.png"};
    gfx::TexturePtr envMap = gfx::Texture::loadCubemap(assets + "/textures/skybox", faces);
    if (!envMap) return 1;
    glBindTexture(GL_TEXTURE_CUBE_MAP, envMap->id());
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glGenerateMipmap(GL_TEXTURE_CUBE_MAP);

    // =========================================================================
    // IBL 预计算（与 L31 相同）
    // =========================================================================
    GLuint captureFBO = 0, captureRBO = 0;
    glGenFramebuffers(1, &captureFBO);
    glGenRenderbuffers(1, &captureRBO);
    const glm::mat4 captureProj = glm::perspective(glm::radians(90.0f), 1.0f, 0.1f, 10.0f);
    const auto views = captureViews();
    const GLuint irradianceMap = newColorCubemap(kIrradianceSize, false);
    const GLuint prefilterMap  = newColorCubemap(kPrefilterSize, true);

    gfx::pushDebugGroup("L32.ibl_precompute");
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

    prefilterShader.use();
    prefilterShader.setInt("uEnvMap", 0);
    prefilterShader.setMat4("uProjection", captureProj);
    envMap->bind(0);
    for (int mip = 0; mip < kPrefilterMips; ++mip) {
        const int mipW = static_cast<int>(kPrefilterSize * std::pow(0.5, mip));
        glBindRenderbuffer(GL_RENDERBUFFER, captureRBO);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, mipW, mipW);
        glViewport(0, 0, mipW, mipW);
        prefilterShader.setFloat("uRoughness",
                                 static_cast<float>(mip) / (kPrefilterMips - 1));
        for (int i = 0; i < 6; ++i) {
            prefilterShader.setMat4("uView", views[i]);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                   GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, prefilterMap, mip);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            cube.draw();
        }
    }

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
    std::printf("[L32] IBL 预计算完成。\n");

    // =========================================================================
    // 运行时
    // =========================================================================
    gfx::Camera camera(glm::vec3(0.0f, 0.0f, 9.0f), glm::vec3(0.0f, 1.0f, 0.0f),
                      -90.0f, 0.0f);
    camera.setMovementSpeed(5.0f);

    const std::array<glm::vec3, 4> lightPos = {{
        {-6.0f, 6.0f, 8.0f}, {6.0f, 6.0f, 8.0f},
        {-6.0f, -6.0f, 8.0f}, {6.0f, -6.0f, 8.0f},
    }};
    const glm::vec3 lightColor(120.0f);

    bool useNormal = true;
    bool useIBL    = true;
    bool showBg    = true;

    window.setKeyCallback([&](int key, int, int action, int) {
        if (action != GLFW_PRESS) return;
        if (key == GLFW_KEY_ESCAPE) glfwSetWindowShouldClose(window.handle(), GLFW_TRUE);
        if (key == GLFW_KEY_1) { useNormal = !useNormal; std::printf("[L32] 法线贴图: %s\n", useNormal ? "开" : "关"); }
        if (key == GLFW_KEY_2) { useIBL = !useIBL; std::printf("[L32] IBL: %s\n", useIBL ? "开" : "关"); }
        if (key == GLFW_KEY_3) { showBg = !showBg; std::printf("[L32] 背景: %s\n", showBg ? "天空盒" : "纯色"); }
        if (key == GLFW_KEY_R) std::printf("[L32] 热重载: %s\n", pbr.tryHotReload() ? "ok" : "-");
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
    constexpr int kCols = 4;
    const float spacing = 2.6f;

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
        const float t = static_cast<float>(glfwGetTime());

        gfx::pushDebugGroup("L32.textured");
        pbr.use();
        pbr.setMat4("uView", view);
        pbr.setMat4("uProjection", proj);
        pbr.setVec3("uCamPos", camera.position());
        pbr.setInt("uLightCount", 4);
        for (int i = 0; i < 4; ++i) {
            pbr.setVec3("uLightPositions[" + std::to_string(i) + "]", lightPos[i]);
            pbr.setVec3("uLightColors[" + std::to_string(i) + "]", lightColor);
        }
        pbr.setFloat("uUVScale", 1.0f);
        pbr.setBool("uUseNormalMap", useNormal);
        pbr.setBool("uUseIBL", useIBL);
        pbr.setFloat("uMaxReflectionLod", static_cast<float>(kPrefilterMips - 1));
        pbr.setInt("uAlbedoMap", 0);
        pbr.setInt("uMetallicMap", 1);
        pbr.setInt("uRoughnessMap", 2);
        pbr.setInt("uNormalMap", 3);
        pbr.setInt("uIrradianceMap", 4);
        pbr.setInt("uPrefilterMap", 5);
        pbr.setInt("uBrdfLUT", 6);
        normalTex->bind(3);
        glActiveTexture(GL_TEXTURE4); glBindTexture(GL_TEXTURE_CUBE_MAP, irradianceMap);
        glActiveTexture(GL_TEXTURE5); glBindTexture(GL_TEXTURE_CUBE_MAP, prefilterMap);
        glActiveTexture(GL_TEXTURE6); glBindTexture(GL_TEXTURE_2D, brdfLUT);

        // 每种材质一行，每行 kCols 个球，缓慢自转以便观察环境反射流动。
        for (int row = 0; row < static_cast<int>(materials.size()); ++row) {
            materials[row].albedo->bind(0);
            materials[row].metallic->bind(1);
            materials[row].roughness->bind(2);
            const int rows = static_cast<int>(materials.size());
            for (int col = 0; col < kCols; ++col) {
                glm::vec3 pos((col - (kCols - 1) / 2.0f) * spacing,
                              (row - (rows - 1) / 2.0f) * spacing, 0.0f);
                glm::mat4 model = glm::translate(glm::mat4(1.0f), pos);
                model = glm::rotate(model, t * 0.15f, glm::vec3(0.0f, 1.0f, 0.0f));
                pbr.setMat4("uModel", model);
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

        if (showBg) {
            glDepthFunc(GL_LEQUAL);
            skybox.use();
            skybox.setMat4("uView", glm::mat4(glm::mat3(view)));
            skybox.setMat4("uProjection", proj);
            skybox.setInt("uSkybox", 0);
            envMap->bind(0);
            cube.draw();
            glDepthFunc(GL_LESS);
        }
    });

    std::printf("[L32] 上排 gold，下排 rusted_iron。按 1/2 切换 法线贴图 / IBL。\n");
    std::printf("[L32] 这是 Stage 6 的终点：贴图材质 + 直接光 + IBL 的完整 PBR。\n");
    window.run();

    glDeleteTextures(1, &irradianceMap);
    glDeleteTextures(1, &prefilterMap);
    glDeleteTextures(1, &brdfLUT);
    glDeleteFramebuffers(1, &captureFBO);
    glDeleteRenderbuffers(1, &captureRBO);
    return 0;
}
