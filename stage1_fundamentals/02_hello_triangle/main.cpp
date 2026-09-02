// =============================================================================
// 第 02 课 — 你好，三角形
// =============================================================================
//
// 学习目标：
//   * 定义顶点数据，并通过顶点缓冲对象（VBO）上传到 GPU。
//   * 声明描述顶点布局的顶点数组对象（VAO）。
//   * 用 GLSL 编写顶点 + 片元着色器，编译并链接为着色器程序。
//   * 用 glDrawArrays 发起一次绘制调用。
//
// 渲染管线一览：
//
//   [顶点数据] -> VBO -> [VAO 布局] -> [顶点着色器]
//                                      -> [光栅化器]
//                                      -> [片元着色器] -> 帧缓冲
//
// 三角形是 OpenGL 能光栅化的最小非退化多边形，因此它是公认的“第一个
// 渲染”。本课用硬编码的片元着色器给它上色；后续课程会读取顶点属性
// 和纹理。
//
// 动手试试：
//   修改清屏颜色或片元着色器的输出颜色。
// =============================================================================

#include "Debug.h"
#include "Window.h"

#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include <cstdio>
#include <fstream>
#include <sstream>

namespace {

/// 从磁盘读入着色器源码文件。后续课程会改用 `gfx::Shader` 辅助类。
std::string readFile(const std::string& path) {
    // 二进制模式打开，如果不加这个标记：文本模式
    std::ifstream f(path, std::ios::binary);
    std::stringstream ss;
    // f.rdbuf() 返回文件流对象 底层缓冲区指针
    // 把整个文件的全部内容，一股脑拷贝进 stringstream 对象 ss 里面
    ss << f.rdbuf();
    return ss.str();
}

/// 编译单个着色器阶段；返回 shader 对象，失败返回 0。
GLuint compileShader(GLenum type, const std::string& source) {
    GLuint shader = glCreateShader(type);
    const char* src = source.c_str();
    glShaderSource(shader, 1, &src, nullptr);
    glCompileShader(shader);

    GLint ok = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        GLint len = 0;
        glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &len);
        std::string log(len, '\0');
        glGetShaderInfoLog(shader, len, nullptr, log.data());
        std::fprintf(stderr, "Shader compile error:\n%s\n", log.c_str());
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

/// 用顶点 + 片元源码构建完整的着色器程序。
GLuint buildProgram(const std::string& vsSrc, const std::string& fsSrc) {
    GLuint vs = compileShader(GL_VERTEX_SHADER, vsSrc);
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, fsSrc);
    GLuint program = glCreateProgram();
    glAttachShader(program, vs);
    glAttachShader(program, fs);
    glLinkProgram(program);

    GLint ok = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (!ok) {
        GLint len = 0;
        glGetProgramiv(program, GL_INFO_LOG_LENGTH, &len);
        std::string log(len, '\0');
        glGetProgramInfoLog(program, len, nullptr, log.data());
        std::fprintf(stderr, "Program link error:\n%s\n", log.c_str());
        glDeleteProgram(program);
        program = 0;
    }
    glDeleteShader(vs);
    glDeleteShader(fs);
    return program;
}

}  // namespace

int main() {
    gfx::Window window({"L02 — Hello Triangle", 1280, 720});

    // --- 顶点数据 ----------------------------------------------------------
    // 裁剪空间中的三个顶点；每个顶点 (x, y, z) 共 3 个 float。
    // 三角形以原点为中心，大约占屏幕中间三分之一。
    constexpr float kVertices[] = {
        -0.5f, -0.5f, 0.0f,   // 左
         0.5f, -0.5f, 0.0f,   // 右
         0.0f,  0.5f, 0.0f,   // 顶
    };

    GLuint vao = 0, vbo = 0;
    glGenVertexArrays(1, &vao);
    glGenBuffers(1, &vbo);

    // 先绑定 VAO，后续的顶点属性状态才会被记录进去。（放到案板上）
    glBindVertexArray(vao);

    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kVertices), kVertices, GL_STATIC_DRAW);

    // 含义：给【属性0】设置读取规则：从当前绑定的GL_ARRAY_BUFFER(vbo)里面读数据
    // 描述布局：属性 0，每顶点 3 个 float，不归一化，
    // 步长 = sizeof(vec3)，偏移 = 0。
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float),
                          reinterpret_cast<void*>(0));
    // 启用第 0 号顶点属性通道，允许从缓冲区读取顶点数据送给着色器
    // 如果不 enable：就算你绑了 VBO、设置了`glVertexAttribPointer`，着色器拿不到顶点数据，渲染会出问题（黑屏 / 乱）。
    glEnableVertexAttribArray(0);
    // 作用：解除当前绑定的 VAO，绑定空对象
    glBindVertexArray(0);
    /*
        VAO 记住什么状态？
        当你 bind 一个 VAO 之后，VAO 会保存：
        1. 各个`glEnableVertexAttribArray()`启用 / 禁用状态
        2. `glVertexAttribPointer()` 顶点格式配置
        3. 关联的 VBO（顶点缓冲区）
        4. EBO/IBO（索引缓冲区）
    */

    // --- 着色器 ------------------------------------------------------------
    // 本课把 GLSL 直接内嵌在代码里以保持自包含；后续课程会通过
    // `gfx::Shader` 辅助类从 .glsl 文件加载。
    const std::string vsSrc = R"(
        #version 460 core
        layout (location = 0) in vec3 aPos;
        void main() {
            gl_Position = vec4(aPos, 1.0);
        }
    )";
    const std::string fsSrc = R"(
        #version 460 core
        out vec4 FragColor;
        void main() {
            FragColor = vec4(0.9f, 0.4f, 0.2f, 1.0f);
        }
    )";
    const GLuint program = buildProgram(vsSrc, fsSrc);
    if (!program) return 1;

    // --- 输入 --------------------------------------------------------------
    window.setKeyCallback([](int key, int, int action, int) {
        if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS) {
            glfwSetWindowShouldClose(glfwGetCurrentContext(), GLFW_TRUE);
        }
    });

    // --- 渲染循环 ----------------------------------------------------------
    window.setFrameCallback([&](float) {
        glUseProgram(program);
        glBindVertexArray(vao);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindVertexArray(0);
    });

    window.run();

    // 清理资源。
    glDeleteVertexArrays(1, &vao);
    glDeleteBuffers(1, &vbo);
    glDeleteProgram(program);
    return 0;
}
