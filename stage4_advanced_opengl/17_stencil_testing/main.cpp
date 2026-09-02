// =============================================================================
// 第 17 课 — 模板测试（Stencil Testing）
// =============================================================================
//
// 学习目标：
//   * 理解模板缓冲（stencil buffer）：每个像素额外的一个 8 位整数「掩码」，
//     用来标记「这个像素属于谁」，后续 pass 据此决定能不能画。
//   * 掌握模板测试的三件套：
//       glStencilFunc(func, ref, mask) —— 怎么比较
//       glStencilOp(sfail, dpfail, dppass) —— 比较/深度的各种结果下怎么写
//       glStencilMask(mask) —— 允不允许写（0x00 = 完全只读）
//   * 用「两遍法」做出经典的物体轮廓描边（outline）效果。
//
// 原理 —— 描边为什么要用模板缓冲：
//   想给物体加一圈边框，最朴素的想法是「画一个放大版的物体当边框」，
//   但放大版会把原物体整个盖住。模板缓冲让我们精确地表达
//   「只画放大版中、原物体没有覆盖到的那部分」：
//
//     第 1 遍：正常画物体，并把它覆盖的像素在模板缓冲里标记为 1。
//              glStencilFunc(GL_ALWAYS, 1, 0xFF) —— 总是通过
//              glStencilMask(0xFF)               —— 允许写入
//     第 2 遍：画放大版，但只允许画在「模板值 != 1」的像素上。
//              glStencilFunc(GL_NOTEQUAL, 1, 0xFF) —— 只画没被标记的
//              glStencilMask(0x00)                 —— 这遍不再改模板
//              glDisable(GL_DEPTH_TEST)            —— 见下方说明
//
//   为什么第 2 遍要关深度测试？放大版的边框在几何上与地板/其他物体
//   相交，会被它们的深度挡住，导致边框缺角。描边是一种「装饰」而非
//   真实几何，直接让它无条件通过深度测试最省事。
//
// 关键陷阱（本课刻意演示）：
//   1. Window 只清 COLOR|DEPTH，模板缓冲要自己清。忘记清 GL_STENCIL_BUFFER_BIT
//      会让上一帧的标记残留，相机一动描边就开始「拖影」。
//   2. glClear(GL_STENCIL_BUFFER_BIT) 受 glStencilMask 影响！如果清屏时
//      模板掩码还停留在上一帧的 0x00，那一次清除会被静默忽略。
//      所以每帧清屏前必须先 glStencilMask(0xFF)。
//   3. 地板不参与描边，画它时要把模板掩码设为 0x00，否则地板也会被标记，
//      从而把它上方的边框「吃掉」。
//
// 操作方式：
//   1           — 关/开描边
//   2           — 切换第 2 遍的深度测试（直接看到「边框缺角」的样子）
//   3           — 故意不清模板缓冲（复现陷阱 1 的拖影）
//   +/-         — 调整描边粗细
//   WASD+鼠标   — 移动视角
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
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace {

/// 与 Stage 3 相同的资源定位逻辑：从当前目录逐级上探寻找 assets/。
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
    std::fprintf(stderr, "[L17] 找不到 assets 目录（当前目录: %s）\n",
                 fs::current_path().string().c_str());
    return "assets";
}

/// 程序化生成的棋盘格纹理，给地板用（沿用 Stage 1/2 的做法，
/// 免去对外部图片的依赖）。
GLuint makeCheckerTexture(int size = 64, int cell = 8) {
    std::vector<unsigned char> pixels(static_cast<size_t>(size) * size * 3);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const bool dark = ((x / cell) + (y / cell)) % 2 == 0;
            const unsigned char v = dark ? 70 : 190;
            const size_t i = (static_cast<size_t>(y) * size + x) * 3;
            pixels[i + 0] = v;
            pixels[i + 1] = v;
            pixels[i + 2] = static_cast<unsigned char>(dark ? 90 : 200);
        }
    }
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, size, size, 0,
                 GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glGenerateMipmap(GL_TEXTURE_2D);
    gfx::labelObject(GL_TEXTURE, "L17.checker", tex);
    return tex;
}

}  // namespace

int main() {
    gfx::Window window({"L17 — 模板测试（轮廓描边）", 1280, 720});
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    const std::string assets = findAssetsRoot();

    gfx::Shader lit(assets + "/shaders/lit.vert", assets + "/shaders/lit.frag");
    gfx::Shader flat(assets + "/shaders/flat.vert", assets + "/shaders/flat.frag");
    if (!lit.valid() || !flat.valid()) return 1;

    gfx::Mesh cube(gfx::geometry::cube(1.0f), "L17.cube");
    gfx::Mesh floorMesh(gfx::geometry::plane(20.0f, 20.0f, 1, 1), "L17.floor");
    const GLuint checker = makeCheckerTexture();

    const glm::vec3 lightDir(-0.35f, -1.0f, -0.45f);

    // sampler 的单元号 + 不变的光照参数：链接后设置一次即可。
    auto applyStaticUniforms = [&] {
        lit.use();
        lit.setInt("uTex", 0);
        lit.setVec3("uLightDir", lightDir);
    };
    applyStaticUniforms();

    gfx::Camera camera(glm::vec3(0.0f, 2.5f, 8.0f), glm::vec3(0.0f, 1.0f, 0.0f),
                      -90.0f, -12.0f);
    camera.setMovementSpeed(5.0f);

    // --- 本课的开关 ---------------------------------------------------------
    bool  outlineEnabled   = true;   // 1
    bool  outlineDepthTest = false;  // 2（默认关闭 = 正确的描边）
    bool  clearStencil     = true;   // 3（默认清除 = 正确行为）
    float outlineScale     = 1.06f;  // +/-

    // 模板测试不是默认开启的，必须显式打开。
    glEnable(GL_STENCIL_TEST);

    window.setKeyCallback([&](int key, int, int action, int) {
        if (action != GLFW_PRESS) return;
        if (key == GLFW_KEY_ESCAPE) {
            glfwSetWindowShouldClose(window.handle(), GLFW_TRUE);
        }
        if (key == GLFW_KEY_1) {
            outlineEnabled = !outlineEnabled;
            std::printf("[L17] 描边: %s\n", outlineEnabled ? "开" : "关");
        }
        if (key == GLFW_KEY_2) {
            outlineDepthTest = !outlineDepthTest;
            std::printf("[L17] 描边 pass 的深度测试: %s%s\n",
                        outlineDepthTest ? "开" : "关",
                        outlineDepthTest ? "（注意边框被地板挡出的缺角）" : "");
        }
        if (key == GLFW_KEY_3) {
            clearStencil = !clearStencil;
            std::printf("[L17] 每帧清模板缓冲: %s%s\n",
                        clearStencil ? "是" : "否",
                        clearStencil ? "" : "（移动视角看拖影）");
        }
        if (key == GLFW_KEY_EQUAL || key == GLFW_KEY_KP_ADD) {
            outlineScale = glm::min(outlineScale + 0.01f, 1.5f);
            std::printf("[L17] 描边缩放: %.2f\n", outlineScale);
        }
        if (key == GLFW_KEY_MINUS || key == GLFW_KEY_KP_SUBTRACT) {
            outlineScale = glm::max(outlineScale - 0.01f, 1.0f);
            std::printf("[L17] 描边缩放: %.2f\n", outlineScale);
        }
        if (key == GLFW_KEY_R) {
            const bool a = lit.tryHotReload();
            const bool b = flat.tryHotReload();
            if (a) applyStaticUniforms();  // 新 program 的 uniform 需重设
            std::printf("[L17] 热重载: lit=%s flat=%s\n",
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

    // 三个被描边的立方体。
    const std::array<glm::vec3, 3> cubePos = {{
        {-2.2f, 0.5f, -0.5f}, {0.0f, 0.5f, 1.2f}, {2.4f, 0.5f, -1.0f},
    }};

    window.setFrameCallback([&](float dt) {
        // --- 相机 -----------------------------------------------------------
        gfx::Camera::Movement m = gfx::Camera::Movement::None;
        if (window.isKeyDown(GLFW_KEY_W)) m |= gfx::Camera::Movement::Forward;
        if (window.isKeyDown(GLFW_KEY_S)) m |= gfx::Camera::Movement::Back;
        if (window.isKeyDown(GLFW_KEY_A)) m |= gfx::Camera::Movement::Left;
        if (window.isKeyDown(GLFW_KEY_D)) m |= gfx::Camera::Movement::Right;
        camera.processKeyboard(m, dt);

        // --- 清屏 -----------------------------------------------------------
        // 陷阱 2：glClear 对模板缓冲的写入同样受 glStencilMask 限制。
        // 上一帧结尾把掩码设成了 0x00（描边 pass），若不先恢复成 0xFF，
        // 这次清除会被驱动静默丢弃。
        glStencilMask(0xFF);
        glClearColor(0.07f, 0.08f, 0.11f, 1.0f);
        // 陷阱 1：Window::run() 只清 COLOR|DEPTH，模板必须自己清。
        GLbitfield mask = GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT;
        if (clearStencil) mask |= GL_STENCIL_BUFFER_BIT;
        glClear(mask);

        glEnable(GL_DEPTH_TEST);

        const glm::mat4 view = camera.viewMatrix();
        const glm::mat4 proj = camera.projectionMatrix(window.aspect());

        lit.use();
        lit.setMat4("uView", view);
        lit.setMat4("uProjection", proj);
        lit.setVec3("uViewPos", camera.position());

        // --- 地板：不参与描边 ------------------------------------------------
        // 陷阱 3：掩码设为 0x00，让地板「只读」模板缓冲。
        // 否则地板覆盖的像素也会被标记为 1，第 2 遍的 GL_NOTEQUAL
        // 就会把落在地板上的那部分边框判为「已占用」而丢弃。
        glStencilMask(0x00);
        glStencilFunc(GL_ALWAYS, 0, 0xFF);

        lit.setBool("uHasTexture", true);
        lit.setFloat("uUVScale", 8.0f);   // 大地板需要平铺纹理
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, checker);
        lit.setMat4("uModel", glm::mat4(1.0f));
        floorMesh.draw();

        // --- 第 1 遍：正常画立方体，同时把它们标记进模板缓冲 ------------------
        gfx::pushDebugGroup("L17.pass1_objects");
        glStencilFunc(GL_ALWAYS, 1, 0xFF);  // 总是通过，参考值 ref = 1
        glStencilMask(0xFF);                // 允许写入模板

        lit.setBool("uHasTexture", false);
        lit.setFloat("uUVScale", 1.0f);
        for (size_t i = 0; i < cubePos.size(); ++i) {
            glm::mat4 model = glm::translate(glm::mat4(1.0f), cubePos[i]);
            model = glm::rotate(model, glm::radians(18.0f * static_cast<float>(i)),
                                glm::vec3(0.0f, 1.0f, 0.0f));
            lit.setMat4("uModel", model);
            lit.setVec3("uColor", glm::vec3(0.85f, 0.45f + 0.15f * static_cast<float>(i), 0.3f));
            cube.draw();
        }
        gfx::popDebugGroup();

        // --- 第 2 遍：画放大版当边框，只落在没被标记的像素上 -------------------
        if (outlineEnabled) {
            gfx::pushDebugGroup("L17.pass2_outline");
            glStencilFunc(GL_NOTEQUAL, 1, 0xFF);  // 模板值 != 1 才画
            glStencilMask(0x00);                  // 这遍不再改模板缓冲
            // 描边是装饰性几何：默认关掉深度测试，避免被地板/彼此遮挡出缺角。
            if (outlineDepthTest) glEnable(GL_DEPTH_TEST);
            else                  glDisable(GL_DEPTH_TEST);

            flat.use();
            flat.setMat4("uView", view);
            flat.setMat4("uProjection", proj);
            flat.setVec3("uColor", glm::vec3(0.15f, 0.95f, 0.85f));

            for (size_t i = 0; i < cubePos.size(); ++i) {
                glm::mat4 model = glm::translate(glm::mat4(1.0f), cubePos[i]);
                model = glm::rotate(model, glm::radians(18.0f * static_cast<float>(i)),
                                    glm::vec3(0.0f, 1.0f, 0.0f));
                // 均匀放大一点点：放大出来的「壳」露在原物体外面的部分就是边框。
                model = glm::scale(model, glm::vec3(outlineScale));
                flat.setMat4("uModel", model);
                cube.draw();
            }
            gfx::popDebugGroup();
        }

        // 恢复成「可写」状态，供下一帧的 glClear 使用（见陷阱 2）。
        glStencilMask(0xFF);
        glStencilFunc(GL_ALWAYS, 0, 0xFF);
        glEnable(GL_DEPTH_TEST);
    });

    window.run();
    glDeleteTextures(1, &checker);
    return 0;
}
