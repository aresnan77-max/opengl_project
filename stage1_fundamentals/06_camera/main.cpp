// =============================================================================
// 第 06 课 — 相机
// =============================================================================
//
// 学习目标：
//   * 实现一个第一人称相机：WASD 移动 + 鼠标视角。
//   * 处理鼠标滚轮缩放（改变 FOV）。
//   * 由 yaw（偏航）/pitch（俯仰）计算相机的基向量（front、right、up）。
//   * 用 glm::lookAt 构建观察矩阵。
//
// 操作方式：
//   WASD       — 移动
//   鼠标       — 环视（光标锁定在窗口内）
//   滚轮       — 拉近/拉远
//   ESC        — 退出
//
// 欧拉角小复习：
//   - Yaw   绕世界 Y 轴旋转（左右转头）。
//   - Pitch 绕相机自身的 right 轴旋转（抬头/低头）。
//   我们把 pitch 限制在 ±89° 以内，避免直视正上/正下方时 front 向量
//   退化导致相机翻转。
//
// 动手试试：
//   在立方体群中飞行穿梭。注意无论相机移动到哪里，深度缓冲都能保证
//   近处的立方体正确遮挡远处的立方体。
// =============================================================================

#include "Camera.h"
#include "Debug.h"
#include "Geometry.h"
#include "Mesh.h"
#include "Window.h"

#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <array>
#include <cstdio>

namespace {

GLuint buildProgram() {
    const std::string vsSrc = R"(
        #version 460 core
        layout (location = 0) in vec3 aPos;
        layout (location = 2) in vec2 aUV;

        out vec2 vUV;

        uniform mat4 uModel;
        uniform mat4 uView;
        uniform mat4 uProjection;

        void main() {
            vUV = aUV;
            gl_Position = uProjection * uView * uModel * vec4(aPos, 1.0);
        }
    )";
    const std::string fsSrc = R"(
        #version 460 core
        in vec2 vUV;
        out vec4 FragColor;

        uniform sampler2D uTex0;
        uniform vec3 uTint;

        void main() {
            vec4 tex = texture(uTex0, vUV);
            FragColor = tex * vec4(uTint, 1.0);
        }
    )";

    auto compile = [](GLenum type, const char* src) {
        GLuint s = glCreateShader(type);
        glShaderSource(s, 1, &src, nullptr);
        glCompileShader(s);
        // 教学代码也要检查编译状态，否则着色器语法错误会无声失败
        GLint ok;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[512];
            glGetShaderInfoLog(s, sizeof(log), nullptr, log);
            std::fprintf(stderr, "Shader compile error:\n%s\n", log);
        }
        return s;
    };
    GLuint vs = compile(GL_VERTEX_SHADER, vsSrc.c_str());
    GLuint fs = compile(GL_FRAGMENT_SHADER, fsSrc.c_str());
    GLuint program = glCreateProgram();
    glAttachShader(program, vs);
    glAttachShader(program, fs);
    glLinkProgram(program);
    // 链接也要检查
    GLint linkOk;
    glGetProgramiv(program, GL_LINK_STATUS, &linkOk);
    if (!linkOk) {
        char log[512];
        glGetProgramInfoLog(program, sizeof(log), nullptr, log);
        std::fprintf(stderr, "Program link error:\n%s\n", log);
    }
    glDeleteShader(vs);
    glDeleteShader(fs);
    return program;
}

GLuint makeCheckerTexture() {
    const int size = 256, cells = 4, cellSize = size / cells;
    std::vector<unsigned char> data(size * size * 3);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const int cx = x / cellSize, cy = y / cellSize;
            const bool on = (cx + cy) % 2 == 0;
            const unsigned char v = on ? 230 : 60;
            const int idx = (y * size + x) * 3;
            data[idx + 0] = v; data[idx + 1] = v; data[idx + 2] = v;
        }
    }
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, size, size, 0,
                 GL_RGB, GL_UNSIGNED_BYTE, data.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glGenerateMipmap(GL_TEXTURE_2D);
    return tex;
}

}  // namespace

int main() {
    gfx::Window window({"L06 — Camera", 1280, 720});

    // 锁定并隐藏光标，让鼠标视角操作接近 FPS 游戏的手感。
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    gfx::Mesh cube(gfx::geometry::cube(1.0f), "cube");

    const GLuint program = buildProgram();
    const GLuint tex0    = makeCheckerTexture();

    const GLint locModel = glGetUniformLocation(program, "uModel");
    const GLint locView  = glGetUniformLocation(program, "uView");
    const GLint locProj  = glGetUniformLocation(program, "uProjection");
    const GLint locTint  = glGetUniformLocation(program, "uTint");
    const GLint locTex0  = glGetUniformLocation(program, "uTex0");

    // 相机初始位置在原点后方，朝 -Z 方向看。
    gfx::Camera camera(glm::vec3(0.0f, 0.0f, 5.0f));
    camera.setMovementSpeed(4.0f);

    const std::array<glm::vec3, 12> cubePositions = {{
        { 0.0f,  0.0f,  0.0f},
        { 2.0f,  5.0f, -15.0f},
        {-1.5f, -2.2f, -2.5f},
        {-3.8f, -2.0f, -12.3f},
        { 2.4f, -0.4f, -3.5f},
        {-1.7f,  3.0f, -7.5f},
        { 1.3f, -2.0f, -2.5f},
        { 1.5f,  2.0f, -2.5f},
        { 1.5f,  0.2f, -1.5f},
        {-1.3f,  1.0f, -1.5f},
        { 4.0f,  4.0f, -8.0f},
        {-4.0f, -4.0f, -10.0f},
    }};
    const std::array<glm::vec3, 12> tints = {{
        {1.0f, 1.0f, 1.0f},
        {1.0f, 0.5f, 0.3f},
        {0.3f, 1.0f, 0.5f},
        {0.5f, 0.3f, 1.0f},
        {1.0f, 1.0f, 0.3f},
        {0.3f, 0.5f, 1.0f},
        {1.0f, 0.3f, 1.0f},
        {0.3f, 1.0f, 1.0f},
        {0.8f, 0.8f, 0.8f},
        {0.6f, 0.6f, 0.6f},
        {0.9f, 0.4f, 0.6f},
        {0.4f, 0.6f, 0.9f},
    }};

    // 记录上一帧的鼠标位置，用来计算位移增量。
    double lastX = window.width() / 2.0;
    double lastY = window.height() / 2.0;
    bool firstMouse = true;

    window.setKeyCallback([&](int key, int, int action, int) {
        if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS) {
            glfwSetWindowShouldClose(glfwGetCurrentContext(), GLFW_TRUE);
        }
    });

    window.setMouseMoveCallback([&](double x, double y) {
        if (firstMouse) {
            lastX = x; lastY = y;
            firstMouse = false;
            return;
        }
        float dx = static_cast<float>(x - lastX);
        float dy = static_cast<float>(lastY - y);  // y 轴方向是反的
        lastX = x; lastY = y;
        camera.processMouse(dx, dy);
    });

    window.setScrollCallback([&](double, double yoffset) {
        camera.processScroll(static_cast<float>(yoffset));
    });

    float totalTime = 0.0f;

    window.setFrameCallback([&](float dt) {
        totalTime += dt;

        // --- 每帧收集移动输入 ---
        gfx::Camera::Movement m = gfx::Camera::Movement::None;
        if (glfwGetKey(window.handle(), GLFW_KEY_W) == GLFW_PRESS) m |= gfx::Camera::Movement::Forward;
        if (glfwGetKey(window.handle(), GLFW_KEY_S) == GLFW_PRESS) m |= gfx::Camera::Movement::Back;
        if (glfwGetKey(window.handle(), GLFW_KEY_A) == GLFW_PRESS) m |= gfx::Camera::Movement::Left;
        if (glfwGetKey(window.handle(), GLFW_KEY_D) == GLFW_PRESS) m |= gfx::Camera::Movement::Right;
        if (glfwGetKey(window.handle(), GLFW_KEY_SPACE) == GLFW_PRESS) m |= gfx::Camera::Movement::Up;
        if (glfwGetKey(window.handle(), GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS) m |= gfx::Camera::Movement::Down;
        camera.processKeyboard(m, dt);

        glUseProgram(program);

        const glm::mat4 view = camera.viewMatrix();
        const glm::mat4 projection = camera.projectionMatrix(window.aspect());
        glUniformMatrix4fv(locView, 1, GL_FALSE, glm::value_ptr(view));
        glUniformMatrix4fv(locProj, 1, GL_FALSE, glm::value_ptr(projection));

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, tex0);
        glUniform1i(locTex0, 0);

        for (size_t i = 0; i < cubePositions.size(); ++i) {
            glm::mat4 model = glm::mat4(1.0f);
            model = glm::translate(model, cubePositions[i]);
            const float angle = glm::radians(20.0f * static_cast<float>(i)) + totalTime * 0.5f;
            model = glm::rotate(model, angle, glm::vec3(1.0f, 0.3f, 0.5f));
            glUniformMatrix4fv(locModel, 1, GL_FALSE, glm::value_ptr(model));
            glUniform3fv(locTint, 1, glm::value_ptr(tints[i]));
            cube.draw();
        }
    });

    window.run();
    glDeleteTextures(1, &tex0);
    glDeleteProgram(program);
    return 0;
}
