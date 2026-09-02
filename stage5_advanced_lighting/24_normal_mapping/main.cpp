// =============================================================================
// 第 24 课 — 法线贴图（Normal Mapping）：用一张贴图伪造几何细节
// =============================================================================
//
// 学习目标：
//   * 理解「切线空间」为什么存在，以及 TBN 基如何把贴图法线接回世界空间。
//   * 亲手对比「关闭 / 开启法线贴图」，看清它到底改变了什么、没改变什么。
//   * 掌握三个最常见的翻车点：sRGB 误加载、绿通道约定、切线数据缺失。
//   * 学会从高度图在 CPU 侧生成法线贴图 —— 理解法线贴图的数据本质。
//
// 核心思想：
//   真实的砖墙有几百万个微小起伏。要用几何表达，需要百万级三角形；
//   而光照其实只关心一件事 —— **每个点的法线朝哪**。
//   于是我们把「起伏导致的法线扰动」预先烘到一张贴图里，
//   几何仍然只用 2 个三角形，逐像素去查这张表。
//   这是实时渲染里「用带宽换算力/几何」思路最经典的一次胜利。
//
// 为什么必须是切线空间而不是世界空间：
//   如果贴图里直接存世界空间法线，那这张砖墙贴图就只能贴在**那一面**
//   朝向固定的墙上；墙一旦旋转，法线就全错了。
//   切线空间是「相对于表面自身」的坐标系（+Z 总是表面外法线方向），
//   同一张贴图因此能贴到任意朝向的任意物体上 —— 可复用性来自这里。
//
// 法线贴图做不到的事（很重要，是下一课的动机）：
//   * 不改变轮廓：模型边缘依旧是平的直线。
//   * 没有自遮挡、没有视差：贴近了平视，凹凸感立刻崩塌。
//   * 没有自阴影：凸起不会在凹陷里投下影子。
//   L25 视差贴图补前两条，L26/L28 的阴影补第三条。
//
// 常见陷阱：
//   1. 法线贴图按 sRGB 加载 → 采样值被 gamma 解码，法线整体歪斜。
//      本课所有数据贴图都传 srgb=false。
//   2. 顶点里没有切线数据（tangent 全为 0）→ TBN 退化成奇异矩阵 → 全黑。
//      Geometry.cpp 里的 quad/cube/sphere 都已提供切线。
//   3. 绿通道约定不一致（OpenGL +Y 上 / DirectX +Y 下）→ 凹凸整体反向。
//      按 3 可以现场切换对比：注意砖面是「凸出来」还是「凹进去」。
//   4. 光源不动 → 根本判断不出法线贴图有没有生效。
//      必须让光动起来，或者自己动起来看高光爬过砖面。
//   5. 忘了 Gram-Schmidt 再正交化 → 低模上光照歪斜（见 normal_map.vert）。
//
// 操作方式：
//   1           — 法线来源：关闭 / normal.png / 由 height.png 现场生成
//   2           — 调试视图：光照 / 世界空间法线 / 法线贴图原始 RGB
//   3           — 翻转绿通道（模拟 DirectX 风格贴图）
//   4           — 光源绕行动画开关
//   +/-         — 法线强度（0 = 退化成平面，>1 夸张凹凸）
//   WASD+空格/Shift+鼠标 — 移动视角（贴近墙面平视，感受法线贴图的极限）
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

#include <stb_image.h>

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
    std::fprintf(stderr, "[L24] 找不到 assets 目录（当前目录: %s）\n",
                 fs::current_path().string().c_str());
    return "assets";
}

// -----------------------------------------------------------------------------
// 从高度图生成切线空间法线贴图（CPU 侧）
// -----------------------------------------------------------------------------
// 这一步是理解法线贴图数据本质的最快途径：法线贴图无非是**高度场的梯度**
// 换了个存法。
//
//   高度场 h(u, v) 的表面可以参数化为 P(u,v) = (u, v, h)。
//   两个切向量：dP/du = (1, 0, dh/du)、dP/dv = (0, 1, dh/dv)
//   法线 = dP/du × dP/dv = (-dh/du, -dh/dv, 1)，归一化即可。
//
// 注意两个细节：
//   * strength 缩放的是梯度（xy），不是缩放最终向量 ——
//     缩放整个向量在归一化后毫无效果。
//   * 采样用中心差分（右减左），并且**环绕取样**（% w），
//     这样生成的法线贴图在平铺时接缝处仍然连续。
GLuint buildNormalMapFromHeight(const std::string& heightPath, float strength) {
    int w = 0, h = 0, channels = 0;
    // 只要 1 个通道：高度是标量。第 4 个参数强制转成灰度。
    unsigned char* pixels = stbi_load(heightPath.c_str(), &w, &h, &channels, 1);
    if (!pixels) {
        std::fprintf(stderr, "[L24] 读取高度图失败: %s\n", heightPath.c_str());
        return 0;
    }

    auto at = [&](int x, int y) -> float {
        // 环绕（repeat）取样：负数取模在 C++ 里结果为负，先加一轮再取模。
        const int xi = ((x % w) + w) % w;
        const int yi = ((y % h) + h) % h;
        return static_cast<float>(pixels[yi * w + xi]) / 255.0f;
    };

    std::vector<unsigned char> out(static_cast<size_t>(w) * h * 3);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            // 中心差分求梯度。范围 [-1,1]，乘 0.5 是差分本身的系数。
            const float dhdu = (at(x + 1, y) - at(x - 1, y)) * 0.5f;
            const float dhdv = (at(x, y + 1) - at(x, y - 1)) * 0.5f;

            glm::vec3 n = glm::normalize(
                glm::vec3(-dhdu * strength, -dhdv * strength, 1.0f));

            // 编码回 [0,1]：这正是着色器里 *2-1 要撤销的那一步。
            const size_t i = (static_cast<size_t>(y) * w + x) * 3;
            out[i + 0] = static_cast<unsigned char>((n.x * 0.5f + 0.5f) * 255.0f);
            out[i + 1] = static_cast<unsigned char>((n.y * 0.5f + 0.5f) * 255.0f);
            out[i + 2] = static_cast<unsigned char>((n.z * 0.5f + 0.5f) * 255.0f);
        }
    }
    stbi_image_free(pixels);

    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    // internalFormat 用 GL_RGB8 而**不是** GL_SRGB8 —— 法线是数据不是颜色。
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, w, h, 0, GL_RGB,
                 GL_UNSIGNED_BYTE, out.data());
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindTexture(GL_TEXTURE_2D, 0);
    std::printf("[L24] 已从高度图生成法线贴图: %dx%d（strength=%.1f）\n",
                w, h, strength);
    return tex;
}

const char* sourceName(int s) {
    switch (s) {
        case 1:  return "normal.png（预烘的切线空间法线贴图）";
        case 2:  return "由 height.png 现场求梯度生成（砖缝更锐利）";
        default: return "关闭（只有几何法线 —— 墙是一块死板的平面）";
    }
}

const char* debugName(int d) {
    switch (d) {
        case 1:  return "世界空间法线（编码为颜色）";
        case 2:  return "法线贴图原始 RGB（应为淡蓝底色）";
        default: return "光照结果";
    }
}

}  // namespace

int main() {
    gfx::Window window({"L24 — 法线贴图（切线空间 / TBN）", 1280, 720});
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    const std::string assets = findAssetsRoot();

    gfx::Shader shader(assets + "/shaders/normal_map.vert",
                      assets + "/shaders/normal_map.frag");
    gfx::Shader lampShader(assets + "/shaders/flat.vert",
                          assets + "/shaders/flat.frag");
    if (!shader.valid() || !lampShader.valid()) return 1;

    // --- 纹理 ---------------------------------------------------------------
    // srgb=false 是硬性要求：法线图与高度图都是**数据**，不是要显示的颜色。
    const std::string heightPath = assets + "/textures/texgen/height.png";
    gfx::TexturePtr normalTex =
        gfx::Texture::loadFromFile(assets + "/textures/texgen/normal.png", false);
    gfx::TexturePtr heightTex = gfx::Texture::loadFromFile(heightPath, false);
    if (!normalTex || !heightTex) return 1;

    const GLuint generatedNormal = buildNormalMapFromHeight(heightPath, 4.0f);

    // --- 几何 ---------------------------------------------------------------
    // quad 的切线是 T=(1,0,0)、B=(0,1,0)、N=(0,0,1)，正好是右手系。
    gfx::Mesh wall(gfx::geometry::quad(1.0f), "L24.wall");
    gfx::Mesh sphere(gfx::geometry::sphere(0.7f, 64, 32), "L24.sphere");
    gfx::Mesh box(gfx::geometry::cube(1.0f), "L24.box");
    gfx::Mesh lamp(gfx::geometry::sphere(0.06f, 16, 8), "L24.lamp");

    gfx::Camera camera(glm::vec3(0.0f, 0.4f, 3.4f), glm::vec3(0.0f, 1.0f, 0.0f),
                      -90.0f, -5.0f);
    camera.setMovementSpeed(3.0f);

    // --- 开关 ---------------------------------------------------------------
    int   source     = 1;      // 1
    int   debugView  = 0;      // 2
    bool  flipGreen  = false;  // 3
    bool  animate    = true;   // 4
    float strength   = 1.0f;   // +/-
    float lightAngle = 0.0f;

    window.setKeyCallback([&](int key, int, int action, int) {
        if (action != GLFW_PRESS) return;
        if (key == GLFW_KEY_ESCAPE) glfwSetWindowShouldClose(window.handle(), GLFW_TRUE);
        if (key == GLFW_KEY_1) {
            source = (source + 1) % 3;
            std::printf("[L24] 法线来源: %s\n", sourceName(source));
        }
        if (key == GLFW_KEY_2) {
            debugView = (debugView + 1) % 3;
            std::printf("[L24] 调试视图: %s\n", debugName(debugView));
        }
        if (key == GLFW_KEY_3) {
            flipGreen = !flipGreen;
            std::printf("[L24] 绿通道: %s —— 注意砖面是凸起还是凹陷\n",
                        flipGreen ? "翻转（DirectX 风格）" : "原样（OpenGL 风格）");
        }
        if (key == GLFW_KEY_4) {
            animate = !animate;
            std::printf("[L24] 光源绕行: %s\n", animate ? "开" : "停（便于静态观察）");
        }
        if (key == GLFW_KEY_EQUAL || key == GLFW_KEY_KP_ADD) {
            strength = glm::min(strength + 0.2f, 4.0f);
            std::printf("[L24] 法线强度 = %.1f\n", strength);
        }
        if (key == GLFW_KEY_MINUS || key == GLFW_KEY_KP_SUBTRACT) {
            strength = glm::max(strength - 0.2f, 0.0f);
            std::printf("[L24] 法线强度 = %.1f%s\n", strength,
                        strength <= 0.001f ? "（等价于关闭法线贴图）" : "");
        }
        if (key == GLFW_KEY_R) {
            std::printf("[L24] 热重载: %s\n",
                        shader.tryHotReload() ? "ok" : "-");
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

    const glm::vec3 lightColor(1.0f, 0.95f, 0.85f);

    window.setFrameCallback([&](float dt) {
        gfx::Camera::Movement m = gfx::Camera::Movement::None;
        if (window.isKeyDown(GLFW_KEY_W)) m |= gfx::Camera::Movement::Forward;
        if (window.isKeyDown(GLFW_KEY_S)) m |= gfx::Camera::Movement::Back;
        if (window.isKeyDown(GLFW_KEY_A)) m |= gfx::Camera::Movement::Left;
        if (window.isKeyDown(GLFW_KEY_D)) m |= gfx::Camera::Movement::Right;
        if (window.isKeyDown(GLFW_KEY_SPACE))      m |= gfx::Camera::Movement::Up;
        if (window.isKeyDown(GLFW_KEY_LEFT_SHIFT)) m |= gfx::Camera::Movement::Down;
        camera.processKeyboard(m, dt);

        if (animate) lightAngle += dt * 0.8f;
        // 光源在墙前方绕小圈：光的入射方向不断变化，
        // 高光与阴暗面才会「爬过」砖面 —— 这是判断法线贴图生效的最强信号。
        const glm::vec3 lightPos(std::cos(lightAngle) * 1.3f,
                                 std::sin(lightAngle) * 0.9f + 0.3f,
                                 1.1f);

        glClearColor(0.03f, 0.035f, 0.05f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        glEnable(GL_CULL_FACE);

        const glm::mat4 view = camera.viewMatrix();
        const glm::mat4 proj = camera.projectionMatrix(window.aspect());

        gfx::pushDebugGroup("L24.normal_mapping");
        shader.use();
        shader.setMat4("uView", view);
        shader.setMat4("uProjection", proj);
        shader.setVec3("uLightPos", lightPos);
        shader.setVec3("uLightColor", lightColor);
        shader.setVec3("uViewPos", camera.position());
        shader.setInt("uMode", source == 0 ? 0 : 1);
        shader.setInt("uDebugView", debugView);
        shader.setBool("uFlipGreen", flipGreen);
        shader.setFloat("uNormalStrength", strength);
        shader.setInt("uNormalMap", 0);
        shader.setInt("uHeightMap", 1);

        // 单元 0 挂当前选中的法线来源。source==0 时挂什么都不影响结果
        // （着色器走几何法线分支），但仍然要绑 —— 未绑定的 sampler2D
        // 在部分驱动上会采到上一次残留的纹理，是很隐蔽的 bug 来源。
        glActiveTexture(GL_TEXTURE0);
        if (source == 2 && generatedNormal) {
            glBindTexture(GL_TEXTURE_2D, generatedNormal);
        } else {
            glBindTexture(GL_TEXTURE_2D, normalTex->id());
        }
        heightTex->bind(1);

        // 墙：一面 5x5 的砖墙，UV 平铺 3 次。
        {
            glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.5f, 0.0f));
            model = glm::scale(model, glm::vec3(5.0f, 5.0f, 1.0f));
            shader.setMat4("uModel", model);
            shader.setFloat("uUVScale", 3.0f);
            wall.draw();
        }

        // 球与立方体：同一张贴图贴在**不同朝向的表面**上依然成立 ——
        // 这就是切线空间存在的意义。球面上尤其明显：
        // 每个像素的 TBN 都不同，而贴图内容完全没变。
        {
            glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(-1.1f, 0.3f, 1.0f));
            model = glm::rotate(model, static_cast<float>(glfwGetTime()) * 0.3f,
                                glm::vec3(0.0f, 1.0f, 0.0f));
            shader.setMat4("uModel", model);
            shader.setFloat("uUVScale", 2.0f);
            sphere.draw();
        }
        {
            glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(1.2f, 0.25f, 1.0f));
            model = glm::rotate(model, static_cast<float>(glfwGetTime()) * 0.4f,
                                glm::vec3(0.35f, 1.0f, 0.2f));
            model = glm::scale(model, glm::vec3(0.9f));
            shader.setMat4("uModel", model);
            shader.setFloat("uUVScale", 1.0f);
            box.draw();
        }
        gfx::popDebugGroup();

        // 光源小球：知道光在哪，才能判断明暗是否合理。
        {
            lampShader.use();
            lampShader.setMat4("uView", view);
            lampShader.setMat4("uProjection", proj);
            lampShader.setMat4("uModel",
                               glm::translate(glm::mat4(1.0f), lightPos));
            lampShader.setVec3("uColor", lightColor);
            lamp.draw();
        }
    });

    std::printf("[L24] 法线来源: %s\n", sourceName(source));
    std::printf("[L24] 关键实验：\n");
    std::printf("      · 按 1 在「关闭 / 贴图 / 由高度图生成」之间循环，"
                "墙面从死板变立体。\n");
    std::printf("      · 按 3 翻转绿通道，凹凸会整体反过来。\n");
    std::printf("      · 贴到墙面前平视（掠射角），凹凸感立刻崩塌 —— "
                "法线贴图不改变几何，这正是 L25 视差贴图的动机。\n");

    window.run();

    if (generatedNormal) glDeleteTextures(1, &generatedNormal);
    return 0;
}
