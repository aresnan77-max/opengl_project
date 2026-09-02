// =============================================================================
// 第 03 课 — 着色器 + 纹理
// =============================================================================
//
// 学习目标：
//   * 使用 `gfx::Shader` 辅助类编译 GLSL。
//   * 程序化生成 2D 纹理（棋盘格 / 渐变），无需外部资源文件。
//   * 把逐顶点颜色（和 UV）属性传给顶点着色器。
//   * 在片元着色器中采样纹理，并混合两张纹理。
//
// 与第 02 课相比的管线变化：
//   - 顶点布局现在同时包含位置（location 0）和颜色/UV（location 1、2），
//     VAO 描述的步长（stride）要跨越所有属性。
//   - uniform（`uMix`）让 CPU 侧可以控制两个纹理采样的混合比例。
//
// 纹理单元：
//   片元着色器可以同时采样多张纹理。每张纹理绑定到一个“纹理单元”
//   （GL_TEXTURE0、GL_TEXTURE1……），着色器里的 `uniform sampler2D`
//   设置为单元*索引*，所以 `0` 就代表 GL_TEXTURE0。我们把两张纹理各自
//   绑到自己的单元上，由着色器混合它们。
//
// 动手试试：
//   按 UP/DOWN 改变两张纹理的混合系数。
// =============================================================================

#include "Debug.h"
#include "Shader.h"
#include "Texture.h"
#include "Window.h"

#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include <cstdio>

// 着色器源码内嵌于此以保持课程自包含；后续课程会通过 `gfx::Shader`
// 从磁盘加载 .glsl 文件。
//
// 注意：必须返回 `gfx::Shader` 对象本身，而不是裸 `GLuint`。
// `gfx::Shader` 的析构函数会调用 `glDeleteProgram`，若返回裸句柄，
// 局部对象在函数结束时析构会把 program 删掉，调用方拿到的是悬空句柄，
// 后续 glGetUniformLocation / glUseProgram / glUniform* 会全部失败
// （GL_INVALID_VALUE 1281 / GL_INVALID_OPERATION 1282）。
namespace {

gfx::Shader buildTriangleProgram() {
    const std::string vsSrc = R"(
        #version 460 core
        layout (location = 0) in vec3 aPos;
        layout (location = 1) in vec3 aColor;
        layout (location = 2) in vec2 aUV;

        out vec3 vColor;
        out vec2 vUV;

        void main() {
            gl_Position = vec4(aPos, 1.0);
            vColor = aColor;
            vUV = aUV;
        }
    )";
    const std::string fsSrc = R"(
        #version 460 core
        in vec3 vColor;
        in vec2 vUV;

        out vec4 FragColor;

        uniform sampler2D uTex0;
        uniform sampler2D uTex1;
        uniform float uMix;

        void main() {
            vec4 c0 = texture(uTex0, vUV);
            vec4 c1 = texture(uTex1, vUV);
            FragColor = mix(c0, c1, uMix) * vec4(vColor, 1.0);
        }
    )";

    return gfx::Shader("triangle", vsSrc.c_str(), fsSrc.c_str());
}

/// 完全在 CPU 侧程序化生成一张棋盘格纹理，让课程无需外部资源即可运行。
/// 返回 GL 纹理句柄。
GLuint makeCheckerTexture(int size = 256, int cells = 8) {
    std::vector<unsigned char> data(size * size * 3);
    const int cellSize = size / cells;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const int cx = x / cellSize;
            const int cy = y / cellSize;
            const bool on = (cx + cy) % 2 == 0;
            const unsigned char v = on ? 220 : 40;
            const int idx = (y * size + x) * 3;
            data[idx + 0] = v;// R
            data[idx + 1] = v;// G
            data[idx + 2] = v;// B
        }
    }
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);//初始化阶段，创建纹理的这一串代码末尾，不是强制必须写解绑 0。不写不会内存泄漏
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, size, size, 0,
                 GL_RGB, GL_UNSIGNED_BYTE, data.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glGenerateMipmap(GL_TEXTURE_2D);
    return tex;
}

/// 生成一张平滑的径向渐变纹理（红 → 黄）。
GLuint makeGradientTexture(int size = 256) {
    std::vector<unsigned char> data(size * size * 3);
    const float half = size * 0.5f;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const float dx = (x - half) / half;
            const float dy = (y - half) / half;
            const float r = std::min(1.0f, std::sqrt(dx * dx + dy * dy));
            const int idx = (y * size + x) * 3;
            data[idx + 0] = static_cast<unsigned char>(255);
            data[idx + 1] = static_cast<unsigned char>(255 * (1.0f - r));
            data[idx + 2] = static_cast<unsigned char>(40);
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
    gfx::Window window({"L03 — Shaders + Textures", 1280, 720});

    // --- 顶点数据：位置、颜色、UV -------------------------------------------
    // 两个三角形拼成一个矩形。UV (0,0) 在左下、(1,1) 在右上，
    // 这样纹理显示时是正的。
    // `constexpr`变量大多放到只读段（`.rodata`）不占用运行时栈；
    constexpr float kVertices[] = {
        // 位置 pos          颜色 color         纹理 uv
        -0.5f, -0.5f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
         0.5f, -0.5f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f,
         0.5f,  0.5f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f,
        -0.5f,  0.5f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f,
    };
    constexpr GLuint kIndices[] = {0, 1, 2, 0, 2, 3};

    GLuint vao = 0, vbo = 0, ebo = 0;
    glGenVertexArrays(1, &vao);
    glGenBuffers(1, &vbo);
    glGenBuffers(1, &ebo);

    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kVertices), kVertices, GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(kIndices), kIndices, GL_STATIC_DRAW);

    const GLsizei stride = 8 * sizeof(float);
    // 属性 0：位置 position (vec3)
    // 固定顶点属性绑定函数
    // 告诉 GPU，顶点缓冲区 (VBO) 里的数据布局是怎样的
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(0);
    // 属性 1：颜色 color (vec3)
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride,
                          reinterpret_cast<void*>(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    // 属性 2：纹理坐标 uv (vec2)
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride,
                          reinterpret_cast<void*>(6 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glBindVertexArray(0);

    // --- 纹理 --------------------------------------------------------------
    const GLuint tex0 = makeCheckerTexture();
    const GLuint tex1 = makeGradientTexture();

    // --- 着色器程序 ----------------------------------------------------------
    gfx::Shader program = buildTriangleProgram();
    if (!program.valid()) return 1;

    // uniform 位置（本课手动缓存）。
    const GLint locMix   = glGetUniformLocation(program.id(), "uMix");
    const GLint locTex0  = glGetUniformLocation(program.id(), "uTex0");
    const GLint locTex1  = glGetUniformLocation(program.id(), "uTex1");

    // --- 状态 --------------------------------------------------------------
    float mixValue = 0.5f;

    window.setKeyCallback([&](int key, int, int action, int) {
        if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS) {
            glfwSetWindowShouldClose(glfwGetCurrentContext(), GLFW_TRUE);
        }
        if (key == GLFW_KEY_UP && action == GLFW_PRESS) {
            mixValue = std::min(1.0f, mixValue + 0.1f);
            std::printf("mix = %.2f\n", mixValue);
        }
        if (key == GLFW_KEY_DOWN && action == GLFW_PRESS) {
            mixValue = std::max(0.0f, mixValue - 0.1f);
            std::printf("mix = %.2f\n", mixValue);
        }
    });

    window.setFrameCallback([&](float) {
        glUseProgram(program.id());

        // 把两张纹理绑到单元 0 和 1，再告诉着色器每个 sampler
        // 从哪个单元读取。
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, tex0);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, tex1);
        glUniform1i(locTex0, 0);
        glUniform1i(locTex1, 1);
        glUniform1f(locMix, mixValue);

        glBindVertexArray(vao);
        glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, nullptr);
        glBindVertexArray(0);
    });

    window.run();

    glDeleteVertexArrays(1, &vao);
    glDeleteBuffers(1, &vbo);
    glDeleteBuffers(1, &ebo);
    glDeleteTextures(1, &tex0);
    glDeleteTextures(1, &tex1);
    // program 由 gfx::Shader 析构释放，无需手动 glDeleteProgram。
    return 0;
}
