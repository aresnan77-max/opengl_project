// =============================================================================
// 第 18 课 — 混合（Blending / 透明）
// =============================================================================
//
// 学习目标：
//   * 理解 OpenGL 的混合方程：
//         结果 = 源颜色 * srcFactor  ⊕  目标颜色 * dstFactor
//     默认的 ⊕ 是加法，srcFactor/dstFactor 由 glBlendFunc 指定。
//     常规透明用 glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA)，
//     代入即为经典的线性插值：result = src*a + dst*(1-a)。
//   * 区分「alpha 裁剪」与「alpha 混合」两条完全不同的技术路线。
//   * 亲手体会透明渲染最核心的约束：**顺序**。
//
// 原理 —— 为什么透明物体必须排序：
//   深度缓冲只能记录「最近的那一个」深度，它天生无法表达
//   「这个像素上叠了三层玻璃」。混合是逐片元、按到达顺序即时进行的，
//   所以最终颜色依赖绘制顺序：
//     - 不透明物体：先画，顺序无关（深度测试帮你排好）。
//     - 透明物体：必须在不透明物体之后，且**由远及近**逐个画。
//   如果由近及远画，近处的玻璃先落到帧缓冲，远处玻璃再来混合时，
//   会把「本该在它前面」的近处玻璃颜色当作背景混进去 —— 层次全乱。
//
//   另一个坑：透明物体之间要不要写深度？
//   若写（glDepthMask(GL_TRUE)），先画的近处玻璃会在深度缓冲留下记录，
//   把后画的远处玻璃直接深度测试掉，于是远处那片玻璃凭空消失。
//   所以混合 pass 里通常 glDepthMask(GL_FALSE)：仍然*读*深度
//   （被不透明墙体遮住的玻璃依然要被剔除），但不*写*深度。
//
// 两条技术路线的取舍：
//   alpha 裁剪（discard）：只有「全透明 / 全不透明」两种结果，
//     不需要排序、不需要关深度写入，性能好 —— 草、树叶、铁丝网首选。
//   alpha 混合：能表达连续的半透明，但要排序、要关深度写入，
//     且与延迟渲染、MSAA 等技术相性差 —— 玻璃、水、UI 才用。
//
// 操作方式：
//   1           — 开/关 GL_BLEND（关掉后玻璃变成不透明的实心块）
//   2           — 开/关 透明物体的由远及近排序（看层次错乱）
//   3           — 开/关 混合 pass 的深度写入（看远处玻璃凭空消失）
//   4           — 草的透明方式在「裁剪 / 混合」之间切换（看黑边 bug）
//   5           — 切换混合函数（常规透明 / 加法 / 预乘 alpha）
//   WASD+鼠标   — 移动视角（务必绕到玻璃群的另一侧观察排序效果）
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

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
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
    std::fprintf(stderr, "[L18] 找不到 assets 目录（当前目录: %s）\n",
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
    gfx::labelObject(GL_TEXTURE, "L18.checker", t);
    return t;
}

/// 程序化「草叶」：中央一片竖直的叶形，四周 alpha = 0。
/// 这是 alpha 裁剪的典型素材。
GLuint makeGrassTexture(int size = 128) {
    std::vector<unsigned char> px(static_cast<size_t>(size) * size * 4, 0);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const float u = static_cast<float>(x) / (size - 1);
            const float v = static_cast<float>(y) / (size - 1);
            // 叶片：底部宽、顶部尖，中轴略微弯曲。
            const float axis     = 0.5f + 0.12f * std::sin(v * 3.14159f);
            const float halfWide = 0.30f * (1.0f - v * v);
            const bool  inside   = std::fabs(u - axis) < halfWide;

            const size_t i = (static_cast<size_t>(y) * size + x) * 4;
            if (inside) {
                // 越靠顶端越黄绿，越靠根部越深绿。
                px[i + 0] = static_cast<unsigned char>(60 + 90 * v);
                px[i + 1] = static_cast<unsigned char>(120 + 90 * v);
                px[i + 2] = static_cast<unsigned char>(50 + 30 * v);
                px[i + 3] = 255;
            }
            // else 保持 (0,0,0,0)：全透明
        }
    }
    GLuint t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    // 裁剪贴图必须用 GL_CLAMP_TO_EDGE：GL_REPEAT 会让左右边缘互相插值，
    // 在叶片边上渗出一条来自对侧的半透明杂边。
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    // 同理不生成 mipmap：缩小时 mipmap 会把 alpha 平均成中间值，
    // 远处的草会整体变淡甚至被 cutoff 抹掉。
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gfx::labelObject(GL_TEXTURE, "L18.grass", t);
    return t;
}

/// 程序化「彩色玻璃」：不透明的窗框 + 半透明的玻璃芯。
GLuint makeGlassTexture(int size = 128) {
    std::vector<unsigned char> px(static_cast<size_t>(size) * size * 4, 0);
    const int frame = size / 12;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const bool isFrame = x < frame || y < frame ||
                                 x >= size - frame || y >= size - frame;
            const size_t i = (static_cast<size_t>(y) * size + x) * 4;
            if (isFrame) {
                px[i + 0] = 40;  px[i + 1] = 30;  px[i + 2] = 25;  px[i + 3] = 255;
            } else {
                px[i + 0] = 120; px[i + 1] = 200; px[i + 2] = 235;
                px[i + 3] = 110;  // ≈ 0.43 的不透明度
            }
        }
    }
    GLuint t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gfx::labelObject(GL_TEXTURE, "L18.glass", t);
    return t;
}

}  // namespace

int main() {
    gfx::Window window({"L18 — 混合（透明与排序）", 1280, 720});
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    const std::string assets = findAssetsRoot();

    // blend.frag 复用 lit.vert 的输出（vFragPos/vNormal/vUV）。
    gfx::Shader shader(assets + "/shaders/lit.vert", assets + "/shaders/blend.frag");
    if (!shader.valid()) return 1;

    gfx::Mesh floorMesh(gfx::geometry::plane(24.0f, 24.0f, 1, 1), "L18.floor");
    gfx::Mesh cube(gfx::geometry::cube(1.0f), "L18.cube");
    gfx::Mesh quad(gfx::geometry::quad(1.0f), "L18.quad");

    const GLuint checker = makeCheckerTexture();
    const GLuint grass   = makeGrassTexture();
    const GLuint glass   = makeGlassTexture();

    const glm::vec3 lightDir(-0.35f, -1.0f, -0.45f);

    auto applyStaticUniforms = [&] {
        shader.use();
        shader.setInt("uTex", 0);
        shader.setVec3("uLightDir", lightDir);
        shader.setFloat("uCutoff", 0.5f);
    };
    applyStaticUniforms();

    gfx::Camera camera(glm::vec3(0.0f, 2.0f, 9.0f), glm::vec3(0.0f, 1.0f, 0.0f),
                      -90.0f, -8.0f);
    camera.setMovementSpeed(5.0f);

    // --- 场景布局 -----------------------------------------------------------
    const std::vector<glm::vec3> grassPos = {
        {-3.0f, 0.5f, -1.0f}, {-1.2f, 0.5f,  0.6f}, { 0.4f, 0.5f, -2.2f},
        { 2.1f, 0.5f,  1.4f}, { 3.4f, 0.5f, -0.7f}, {-2.0f, 0.5f,  2.6f},
    };
    // 故意让这几片玻璃沿 Z 轴前后错开，排序开/关的差异才明显。
    const std::vector<glm::vec3> glassPos = {
        {-1.6f, 0.75f,  3.2f}, {-0.5f, 0.75f,  1.0f}, { 0.6f, 0.75f, -1.2f},
        { 1.7f, 0.75f, -3.4f}, { 2.8f, 0.75f,  2.0f},
    };

    // --- 本课的开关 ---------------------------------------------------------
    bool blendEnabled   = true;   // 1
    bool sortEnabled    = true;   // 2
    bool glassDepthWrite= false;  // 3（默认关 = 正确行为）
    bool grassCutout    = true;   // 4（默认裁剪 = 正确行为）
    int  blendPreset    = 0;      // 5

    const char* presetNames[] = {"常规透明 SRC_ALPHA/ONE_MINUS_SRC_ALPHA",
                                 "加法混合 SRC_ALPHA/ONE（发光感）",
                                 "预乘 alpha ONE/ONE_MINUS_SRC_ALPHA"};

    auto applyBlendPreset = [&] {
        switch (blendPreset) {
            case 1:  glBlendFunc(GL_SRC_ALPHA, GL_ONE); break;
            case 2:  glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); break;
            default: glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); break;
        }
    };
    applyBlendPreset();

    window.setKeyCallback([&](int key, int, int action, int) {
        if (action != GLFW_PRESS) return;
        if (key == GLFW_KEY_ESCAPE) glfwSetWindowShouldClose(window.handle(), GLFW_TRUE);
        if (key == GLFW_KEY_1) {
            blendEnabled = !blendEnabled;
            std::printf("[L18] GL_BLEND: %s\n", blendEnabled ? "开" : "关（玻璃变实心）");
        }
        if (key == GLFW_KEY_2) {
            sortEnabled = !sortEnabled;
            std::printf("[L18] 由远及近排序: %s\n",
                        sortEnabled ? "开" : "关（注意玻璃层次错乱）");
        }
        if (key == GLFW_KEY_3) {
            glassDepthWrite = !glassDepthWrite;
            std::printf("[L18] 混合 pass 写深度: %s\n",
                        glassDepthWrite ? "开（远处玻璃会被近处挡掉）" : "关");
        }
        if (key == GLFW_KEY_4) {
            grassCutout = !grassCutout;
            std::printf("[L18] 草的透明方式: %s\n",
                        grassCutout ? "alpha 裁剪（discard）"
                                    : "alpha 混合（注意透明区域的黑边/遮挡 bug）");
        }
        if (key == GLFW_KEY_5) {
            blendPreset = (blendPreset + 1) % 3;
            applyBlendPreset();
            std::printf("[L18] 混合函数: %s\n", presetNames[blendPreset]);
        }
        if (key == GLFW_KEY_R) {
            const bool ok = shader.tryHotReload();
            if (ok) applyStaticUniforms();
            std::printf("[L18] 热重载着色器: %s\n", ok ? "成功" : "失败");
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

    // 排序用的临时数组，避免每帧重新分配。
    std::vector<glm::vec3> sortedGlass;
    sortedGlass.reserve(glassPos.size());

    window.setFrameCallback([&](float dt) {
        gfx::Camera::Movement m = gfx::Camera::Movement::None;
        if (window.isKeyDown(GLFW_KEY_W)) m |= gfx::Camera::Movement::Forward;
        if (window.isKeyDown(GLFW_KEY_S)) m |= gfx::Camera::Movement::Back;
        if (window.isKeyDown(GLFW_KEY_A)) m |= gfx::Camera::Movement::Left;
        if (window.isKeyDown(GLFW_KEY_D)) m |= gfx::Camera::Movement::Right;
        camera.processKeyboard(m, dt);

        glClearColor(0.07f, 0.08f, 0.11f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);

        shader.use();
        shader.setMat4("uView", camera.viewMatrix());
        shader.setMat4("uProjection", camera.projectionMatrix(window.aspect()));
        shader.setVec3("uViewPos", camera.position());
        shader.setFloat("uAlpha", 1.0f);

        // =====================================================================
        // 第 1 遍：不透明几何体。先画，让深度缓冲填上正确的遮挡信息。
        // =====================================================================
        gfx::pushDebugGroup("L18.opaque");
        shader.setInt("uAlphaMode", 0);
        shader.setBool("uHasTexture", true);

        // 地板
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, checker);
        shader.setFloat("uUVScale", 10.0f);
        shader.setMat4("uModel", glm::mat4(1.0f));
        floorMesh.draw();

        // 两个不透明立方体，作为「透过玻璃能看到什么」的参照物。
        shader.setBool("uHasTexture", false);
        shader.setFloat("uUVScale", 1.0f);
        for (int i = 0; i < 2; ++i) {
            glm::mat4 model = glm::translate(
                glm::mat4(1.0f), glm::vec3(-4.5f + 9.0f * i, 0.5f, -4.5f));
            shader.setMat4("uModel", model);
            shader.setVec3("uColor", glm::vec3(0.85f, 0.4f, 0.3f));
            cube.draw();
        }
        gfx::popDebugGroup();

        // =====================================================================
        // 第 2 遍：草（alpha 裁剪）。
        // 裁剪路线不需要排序也不需要关深度写入 —— 这正是它的最大优势，
        // 所以可以和不透明物体一样随便画。
        // =====================================================================
        gfx::pushDebugGroup("L18.grass_cutout");
        shader.setInt("uAlphaMode", grassCutout ? 1 : 2);
        shader.setBool("uHasTexture", true);
        shader.setFloat("uUVScale", 1.0f);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, grass);

        if (!grassCutout) {
            // 走混合路线时才需要开混合。这里*故意*不关深度写入、不排序，
            // 让「透明区域挡住后面的草」这个 bug 暴露出来。
            glEnable(GL_BLEND);
            applyBlendPreset();
        }
        for (const glm::vec3& p : grassPos) {
            // 每株草用两片交叉的 quad，从任何角度看都有体积。
            for (int k = 0; k < 2; ++k) {
                glm::mat4 model = glm::translate(glm::mat4(1.0f), p);
                model = glm::rotate(model, glm::radians(k * 90.0f),
                                    glm::vec3(0.0f, 1.0f, 0.0f));
                shader.setMat4("uModel", model);
                quad.draw();
            }
        }
        glDisable(GL_BLEND);
        gfx::popDebugGroup();

        // =====================================================================
        // 第 3 遍：玻璃（alpha 混合）。必须最后画，且由远及近。
        // =====================================================================
        gfx::pushDebugGroup("L18.glass_blend");
        sortedGlass.assign(glassPos.begin(), glassPos.end());
        if (sortEnabled) {
            // 按到相机的距离**降序**排列 = 由远及近绘制。
            // 用距离平方即可，省一次开方且比较结果等价。
            const glm::vec3 eye = camera.position();
            std::sort(sortedGlass.begin(), sortedGlass.end(),
                      [&eye](const glm::vec3& a, const glm::vec3& b) {
                          const glm::vec3 da = a - eye;
                          const glm::vec3 db = b - eye;
                          return glm::dot(da, da) > glm::dot(db, db);
                      });
        }

        if (blendEnabled) {
            glEnable(GL_BLEND);
            applyBlendPreset();
        }
        // 关深度写入：玻璃之间互不遮挡，但仍然*读*深度，
        // 因此被不透明立方体挡住的玻璃部分依旧会被正确剔除。
        glDepthMask(glassDepthWrite ? GL_TRUE : GL_FALSE);

        shader.setInt("uAlphaMode", 2);
        shader.setBool("uHasTexture", true);
        shader.setFloat("uUVScale", 1.0f);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, glass);

        for (const glm::vec3& p : sortedGlass) {
            glm::mat4 model = glm::translate(glm::mat4(1.0f), p);
            model = glm::scale(model, glm::vec3(1.5f, 1.5f, 1.0f));
            shader.setMat4("uModel", model);
            quad.draw();
        }

        // 恢复默认状态，避免影响下一帧的清屏与不透明 pass。
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
        gfx::popDebugGroup();
    });

    window.run();
    const GLuint textures[] = {checker, grass, glass};
    glDeleteTextures(3, textures);
    return 0;
}
