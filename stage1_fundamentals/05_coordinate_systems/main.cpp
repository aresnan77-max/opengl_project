// =============================================================================
// 第 05 课 — 坐标系
// =============================================================================
//
// 学习目标：
//   * 在世界空间的不同位置渲染同一个立方体的多个实例。
//   * 开启深度测试，让片元被正确遮挡。
//   * 每次绘制时构建并上传 model、view、projection 三个矩阵。
//   * 理解 局部 -> 世界 -> 相机 -> 裁剪 的变换链。
//
// 为什么需要深度测试？
//   没有深度缓冲时，OpenGL 只能按绘制调用的先后顺序画三角形，
//   位于后方的立方体会直接覆盖画在前方立方体之上。深度缓冲为每个像素
//   记录“到目前为止最近的片元的 z 值”，新片元只有更近时才会被绘制。
//   这是任何 3D 场景都必须开启的最重要的一项状态。
//
// 动手试试：
//   注释掉 `glEnable(GL_DEPTH_TEST)` 以及深度缓冲的清除，
//   就能看到立方体按错误顺序互相覆盖；重新开启后画面恢复正常。
// =============================================================================

#include "Debug.h"
#include "Geometry.h"
#include "Mesh.h"
#include "Window.h"

#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <cstdio>
#include <array>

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
    gfx::Window window({"L05 — Coordinate Systems", 1280, 720});

    // 深度测试对任何 3D 场景都必不可少。
    // （Window 构造函数已经开启了 GL_DEPTH_TEST，
    //   但每帧还必须清除深度缓冲——Window::run 已经帮我们做了。）
    glEnable(GL_DEPTH_TEST);

    // 用几何辅助函数构建一个单位立方体。
    // 外层括号 = 构造函数参数
    gfx::Mesh cube(gfx::geometry::cube(1.0f), "cube");

    const GLuint program = buildProgram();
    const GLuint tex0    = makeCheckerTexture();

    const GLint locModel = glGetUniformLocation(program, "uModel");
    const GLint locView  = glGetUniformLocation(program, "uView");
    const GLint locProj  = glGetUniformLocation(program, "uProjection");
    const GLint locTint  = glGetUniformLocation(program, "uTint");
    const GLint locTex0  = glGetUniformLocation(program, "uTex0");

    // 10 个立方体的世界坐标（松散分布的网格）。
    const std::array<glm::vec3, 10> cubePositions = {{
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
    }};

    // 每个立方体的着色（tint），便于区分彼此。
    const std::array<glm::vec3, 10> tints = {{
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
    }};

    float totalTime = 0.0f;

    window.setKeyCallback([](int key, int, int action, int) {
        if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS) {
            glfwSetWindowShouldClose(glfwGetCurrentContext(), GLFW_TRUE);
        }
    });

    window.setFrameCallback([&](float dt) {
        totalTime += dt;

        glUseProgram(program);

        // 观察矩阵：固定相机，从侧面一点的角度看向场景原点。
        glm::mat4 view = glm::lookAt(glm::vec3(4.0f, 3.0f, 6.0f),
                                     glm::vec3(0.0f, 0.0f, 0.0f),
                                     glm::vec3(0.0f, 1.0f, 0.0f));
        // 投影矩阵：45 度视场角（FOV）的透视投影。
        glm::mat4 projection = glm::perspective(
            glm::radians(45.0f),
            static_cast<float>(window.width()) / window.height(),
            0.1f, 100.0f);

        glUniformMatrix4fv(locView, 1, GL_FALSE, glm::value_ptr(view));
        glUniformMatrix4fv(locProj, 1, GL_FALSE, glm::value_ptr(projection));

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, tex0);
        glUniform1i(locTex0, 0);

        // 逐个绘制立方体：摆到各自位置、应用各自着色、缓慢自转。
        // 同一份 shader 代码，每次绘制前只换“参数值”
        for (size_t i = 0; i < cubePositions.size(); ++i) {
            glm::mat4 model = glm::mat4(1.0f);
            model = glm::translate(model, cubePositions[i]);
            const float angle = glm::radians(20.0f * static_cast<float>(i)) + totalTime;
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

// 现在画 10 个物体 = 10 次 draw call，完全没问题。
// 但如果要画 1 万根草、10 万粒子，每帧 10 万次 draw call 的 CPU 开销就爆炸了。
// 届时会学到 实例化渲染（Instancing）：