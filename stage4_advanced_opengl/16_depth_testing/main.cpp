// =============================================================================
// 第 16 课 — 深度测试
// =============================================================================
//
// 学习目标：
//   * 理解深度缓冲（depth buffer / z-buffer）如何决定“谁遮住谁”。
//   * 深度值的来源：NDC 的 z 被投影矩阵变换为 [0,1] 区间（本项目 GLM 用
//     GLM_FORCE_DEPTH_ZERO_TO_ONE，与 DirectX 一致）。
//   * 用 glDepthFunc 改变深度比较规则，直观看到“深度测试在做什么”。
//
// 原理：
//   每次绘制，GPU 先做一次每个片元与当前深度缓冲里“最靠近相机距离”的
//   比较（默认 GL_LESS：新的片元 z 小于已存的才写入）。通过则写入颜色，
//   相当于 GPU 端自动把远近物体正确排序，省去 CPU 端排序。
//
//   - glEnable(GL_DEPTH_TEST) 开启；不开启则按绘制顺序覆盖，错误结果。
//   - glDepthFunc(GL_NEVER/GL_ALWAYS/GL_LESS/GL_EQUAL/GL_GREATER…) 决定规则。
//   - glDepthMask(GLenum) 控制“是否写入深度”但不受比较影响。
//
// 操作方式：
//   1 2 3       — 切换不同的 glDepthFunc（LESS / ALWAYS / GREATER）
//   SPACE       — 切换深度写入开关
//   WASD+鼠标   — 观察立方体群遮挡是否正确
//   ESC         — 退出
// =============================================================================

#include "Camera.h"
#include "Debug.h"
#include "Geometry.h"
#include "Mesh.h"
#include "Window.h"
#include "Shader.h"

#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <array>
#include <cstdio>

namespace {

GLuint buildProgram() {
    const std::string vsSrc = R"(
        #version 460 core
        layout (location = 0) in vec3 aPos;

        uniform mat4 uModel;
        uniform mat4 uView;
        uniform mat4 uProjection;

        void main() {
            gl_Position = uProjection * uView * uModel * vec4(aPos, 1.0);
        }
    )";
    const std::string fsSrc = R"(
        #version 460 core
        out vec4 FragColor;
        uniform vec3 uColor;
        void main() {
            FragColor = vec4(uColor, 1.0);
        }
    )";
    return gfx::buildShaderProgram(vsSrc, fsSrc, "L16");
}

}  // namespace

int main() {
    gfx::Window window({"L16 — Depth Testing", 1280, 720});
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    gfx::Mesh cube(gfx::geometry::cube(1.0f), "cube");
    const GLuint program = buildProgram();

    gfx::Camera camera(glm::vec3(0.0f, 0.0f, 6.0f));
    camera.setMovementSpeed(4.0f);

    // 深度测试默认是关闭的；显式开启，让 GPU 做正确的遮挡。
    glEnable(GL_DEPTH_TEST);

    // 当前深度比较规则 / 是否写入
    GLenum depthFunc = GL_LESS;
    GLboolean depthMask = GL_TRUE;

    window.setKeyCallback([&](int key, int, int action, int) {
        if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS)
            glfwSetWindowShouldClose(glfwGetCurrentContext(), GLFW_TRUE);
        // 1/2/3 切换深度比较规则
        if (action == GLFW_PRESS) {
            if (key == GLFW_KEY_1) depthFunc = GL_LESS;
            if (key == GLFW_KEY_2) depthFunc = GL_ALWAYS;    // 永远通过：完全按绘制顺序
            if (key == GLFW_KEY_3) depthFunc = GL_GREATER;   // 只保留更远的：结果“反的”
            if (key == GLFW_KEY_SPACE) depthMask = !depthMask;
            std::printf("[L16] depthFunc=0x%04X  depthMask=%s\n",
                        depthFunc, depthMask ? "true" : "false");
        }
    });

    double lastX = window.width() / 2.0, lastY = window.height() / 2.0;
    bool first = true;
    window.setMouseMoveCallback([&](double x, double y) {
        if (first) { lastX = x; lastY = y; first = false; return; }
        camera.processMouse(static_cast<float>(x - lastX),
                            static_cast<float>(lastY - y));
        lastX = x; lastY = y;
    });
    window.setScrollCallback([&](double, double yo) {
        camera.processScroll(static_cast<float>(yo));
    });

    const std::array<glm::vec3, 10> pos = {{
        { 0.0f,  0.0f,  0.0f}, { 2.0f,  1.0f, -2.0f},
        {-1.5f, -0.5f, -1.5f}, {-2.0f,  1.5f, -3.0f},
        { 1.5f, -1.5f, -2.5f}, { 0.0f,  2.0f, -4.0f},
        { 3.0f,  0.0f, -3.5f}, {-3.0f,  0.0f, -2.0f},
        { 1.0f, -2.5f, -1.0f}, {-1.0f,  2.5f, -1.0f},
    }};

    window.setFrameCallback([&](float) {
        // 应用当帧的深度规则
        glDepthFunc(depthFunc);
        glDepthMask(depthMask);

        glClearColor(0.1f, 0.1f, 0.12f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        gfx::Camera::Movement m = gfx::Camera::Movement::None;
        if (glfwGetKey(window.handle(), GLFW_KEY_W) == GLFW_PRESS) m |= gfx::Camera::Movement::Forward;
        if (glfwGetKey(window.handle(), GLFW_KEY_S) == GLFW_PRESS) m |= gfx::Camera::Movement::Back;
        if (glfwGetKey(window.handle(), GLFW_KEY_A) == GLFW_PRESS) m |= gfx::Camera::Movement::Left;
        if (glfwGetKey(window.handle(), GLFW_KEY_D) == GLFW_PRESS) m |= gfx::Camera::Movement::Right;
        camera.processKeyboard(m, static_cast<float>(1.0f / 60.0));

        glUseProgram(program);
        const glm::mat4 view = camera.viewMatrix();
        const glm::mat4 proj = camera.projectionMatrix(window.aspect());
        glUniformMatrix4fv(glGetUniformLocation(program, "uView"), 1, GL_FALSE, glm::value_ptr(view));
        glUniformMatrix4fv(glGetUniformLocation(program, "uProjection"), 1, GL_FALSE, glm::value_ptr(proj));

        for (size_t i = 0; i < pos.size(); ++i) {
            glm::mat4 model = glm::translate(glm::mat4(1.0f), pos[i]);
            model = glm::rotate(model, glm::radians(20.0f * static_cast<float>(i)), glm::vec3(1.0f, 0.3f, 0.5f));
            glUniformMatrix4fv(glGetUniformLocation(program, "uModel"), 1, GL_FALSE, glm::value_ptr(model));
            glUniform3f(glGetUniformLocation(program, "uColor"),
                        0.2f + 0.6f * (i % 3 == 0), 0.3f + 0.5f * (i % 3 == 1), 0.8f);
            cube.draw();
        }
    });

    window.run();
    glDeleteProgram(program);
    return 0;
}