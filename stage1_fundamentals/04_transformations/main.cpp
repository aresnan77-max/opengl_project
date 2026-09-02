// =============================================================================
// 第 04 课 — 变换
// =============================================================================
//
// 学习目标：
//   * 用 GLM 构建平移、旋转、缩放矩阵。
//   * 组合出模型矩阵（model）并以 uniform 上传。
//   * 让矩形随时间旋转起来。
//   * 把 model + view + projection 组合为最终的裁剪空间位置。
//
// 需要内化的坐标空间：
//
//   局部 local --(model)--> 世界 world --(view)--> 相机 camera --(proj)--> 裁剪 clip
//
// 在顶点着色器中：
//   gl_Position = projection * view * model * vec4(aPos, 1.0);
//
// 顺序很重要：矩阵乘法*不满足*交换律。我们先应用 model（局部 → 世界），
// 再 view，最后 projection。
//
// 动手试试：
//   矩形绕自身中心旋转。调整 `rotationSpeed` 或下面的平移/缩放，
//   观察每个矩阵对结果的影响。
// =============================================================================

#include "Debug.h"
#include "Window.h"

#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <cstdio>

namespace {

    // uniform = CPU 向 GPU 传递的“全局常量”
    // 表示这个变量的值由 C++ 应用程序设置，在整个 draw call 期间对所有顶点/片元保持不变。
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

        void main() {
            FragColor = texture(uTex0, vUV);
        }
    )";

    GLuint vs = 0, fs = 0;
    auto compile = [](GLenum type, const char *src) {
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
    vs = compile(GL_VERTEX_SHADER, vsSrc.c_str());
    fs = compile(GL_FRAGMENT_SHADER, fsSrc.c_str());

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
    const int size = 256, cells = 8, cellSize = size / cells;
    std::vector<unsigned char> data(size * size * 3);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const int cx = x / cellSize, cy = y / cellSize;
            const bool on = (cx + cy) % 2 == 0;
            const unsigned char v = on ? 220 : 40;
            const int idx = (y * size + x) * 3;
            data[idx + 0] = v; data[idx + 1] = v; data[idx + 2] = v;
        }
    }
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    // 声明这块纹理的尺寸和格式（顺便分配显存）
    // 拷贝像素数据进去
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, size, size, 0,
                 GL_RGB, GL_UNSIGNED_BYTE, data.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glGenerateMipmap(GL_TEXTURE_2D);
    return tex;
}

}  // namespace

int main() {
    gfx::Window window({"L04 — Transformations", 1280, 720});

    // --- 几何体：一个矩形（以三角形带 TRIANGLE_STRIP 绘制）-------------------
    // 顶点顺序经过选择，使 GL_TRIANGLE_STRIP 产出环绕方向正确的矩形，
    // 且 UV 从左下 (0,0) 映射到右上 (1,1)。
    // 这些顶点使用的是 NDC（Normalized Device Coordinates，标准化设备坐标），原点在屏幕正中心
    constexpr float kVertices[] = {
        // 位置 pos           纹理 uv
        -0.5f, -0.5f, 0.0f, 0.0f, 0.0f,   // 左下
         0.5f, -0.5f, 0.0f, 1.0f, 0.0f,   // 右下
        -0.5f,  0.5f, 0.0f, 0.0f, 1.0f,   // 左上
         0.5f,  0.5f, 0.0f, 1.0f, 1.0f,   // 右上
    };

    GLuint vao = 0, vbo = 0;
    glGenVertexArrays(1, &vao);
    glGenBuffers(1, &vbo);

    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kVertices), kVertices, GL_STATIC_DRAW);

    const GLsizei stride = 5 * sizeof(float);
    // 槽位 0：位置 position (vec3)
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(0);
    // 槽位 2：纹理坐标 uv (vec2)
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride,
                          reinterpret_cast<void*>(3 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glBindVertexArray(0);

    const GLuint program = buildProgram();
    const GLuint tex0    = makeCheckerTexture();

    // uniform 位置。
    const GLint locModel = glGetUniformLocation(program, "uModel");
    const GLint locView  = glGetUniformLocation(program, "uView");
    const GLint locProj  = glGetUniformLocation(program, "uProjection");
    const GLint locTex0  = glGetUniformLocation(program, "uTex0");

    window.setKeyCallback([](int key, int, int action, int) {
        if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS) {
            glfwSetWindowShouldClose(glfwGetCurrentContext(), GLFW_TRUE);
        }
    });

    const float rotationSpeed = 90.0f;  // 每秒旋转的度数
    float totalTime = 0.0f;

    window.setFrameCallback([&](float dt) {
        totalTime += dt;
        const float angle = glm::radians(rotationSpeed * totalTime);

        // --- 模型矩阵：平移、旋转、再缩放 -----------------------------------
        // 从右往左读：先缩放，再旋转，最后平移。
        glm::mat4 model = glm::mat4(1.0f);
        model = glm::translate(model, glm::vec3(0.0f, 0.0f, 0.0f));
        model = glm::rotate(model, angle, glm::vec3(0.0f, 0.0f, 1.0f));
        model = glm::scale(model, glm::vec3(1.0f));

        // --- 观察矩阵：移动整个世界，使相机位于原点 -------------------------
        glm::mat4 view = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, -3.0f));

        // --- 投影矩阵：透视投影（FOV、宽高比、近/远平面）---------------------
        glm::mat4 projection = glm::perspective(
            glm::radians(45.0f),
            static_cast<float>(window.width()) / window.height(),
            0.1f, 100.0f);

        glUseProgram(program);
        // 上传三个矩阵
        // 边约定一致 → 不用转置 → GL_FALSE
        glUniformMatrix4fv(locModel, 1, GL_FALSE, glm::value_ptr(model));
        glUniformMatrix4fv(locView,  1, GL_FALSE, glm::value_ptr(view));
        glUniformMatrix4fv(locProj,  1, GL_FALSE, glm::value_ptr(projection));
        // 绑定纹理 三步缺一不可
        // 「接下来的 glBindTexture 操作 0 号插槽」
        // 这是一个全局开关，设置后会一直保持，直到下次改它
        glActiveTexture(GL_TEXTURE0);
        // 「把 tex0 这个纹理对象，挂到当前插槽(0号)的2D槽位上」
        glBindTexture(GL_TEXTURE_2D, tex0);
        // 「告诉 shader：你的 uTex0 采样器去 0 号插槽取数据」
        // 注意 sampler 是唯一一种赋值给它的数表示"编号"而非数据的 uniform
        glUniform1i(locTex0, 0);

        glBindVertexArray(vao);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glBindVertexArray(0);
    });

    window.run();

    glDeleteVertexArrays(1, &vao);
    glDeleteBuffers(1, &vbo);
    glDeleteTextures(1, &tex0);
    glDeleteProgram(program);
    return 0;
}

