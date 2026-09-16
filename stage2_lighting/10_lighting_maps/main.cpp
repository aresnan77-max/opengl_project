// =============================================================================
// 第 10 课 — 光照贴图
// =============================================================================
//
// 学习目标：
//   * 用漫反射贴图（diffuse map）和高光贴图（specular map）替代纯色材质。
//   * 把多张纹理绑定到不同的纹理单元。
//   * 理解“逐像素”的材质属性：同一表面上有些像素发亮、有些像素哑暗。
//
// 本课用到的贴图：
//   - 漫反射贴图：表面的基础颜色（替代 material.diffuse）。
//   - 高光贴图：灰度掩码，控制每个像素有多亮。
//                黑色像素没有高光，白色像素完全反光。
//
//   两张贴图都由程序生成，因此课程无需外部资源文件即可运行：
//     - 漫反射：彩色棋盘格
//     - 高光：深色背景上的一条亮十字（只有十字区域反光）
//
// 纹理单元：
//   uMaterial.diffuse  → 单元 0
//   uMaterial.specular → 单元 1
//   sampler uniform 里存的是*单元索引*，而不是纹理句柄。
//
// 动手试试：
//   立方体的漫反射颜色来自棋盘格纹理，只有每个面中央的十字区域
//   会反光（由高光贴图决定）。移动光源和相机，
//   观察高光只出现在发亮条纹上。
// =============================================================================

#include "Camera.h"
#include "Shader.h"
#include "Debug.h"
#include "Geometry.h"
#include "Mesh.h"
#include "Window.h"

#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

namespace {

GLuint buildProgram() {
    const std::string vsSrc = R"(
        #version 460 core
        layout (location = 0) in vec3 aPos;
        layout (location = 1) in vec3 aNormal;
        layout (location = 2) in vec2 aUV;

        out vec3 vFragPos;
        out vec3 vNormal;
        out vec2 vUV;

        uniform mat4 uModel;
        uniform mat4 uView;
        uniform mat4 uProjection;

        void main() {
            vFragPos = vec3(uModel * vec4(aPos, 1.0));
            vNormal = mat3(uModel) * aNormal;
            vUV = aUV;
            gl_Position = uProjection * uView * uModel * vec4(aPos, 1.0);
        }
    )";
    const std::string fsSrc = R"(
        #version 460 core
        in vec3 vFragPos;
        in vec3 vNormal;
        in vec2 vUV;

        out vec4 FragColor;

        struct Material {
            sampler2D diffuse;
            sampler2D specular;
            float     shininess;
        };

        uniform Material uMaterial;
        uniform vec3 uLightPos;
        uniform vec3 uLightColor;
        uniform vec3 uViewPos;

        void main() {
            // 采样漫反射贴图与高光贴图。
            vec3 diffuseTex = vec3(texture(uMaterial.diffuse, vUV));
            vec3 specularTex = vec3(texture(uMaterial.specular, vUV));

            // 环境光：取漫反射颜色的一小部分。
            vec3 ambient = 0.1 * diffuseTex;

            // 漫反射。
            vec3 N = normalize(vNormal);
            vec3 L = normalize(uLightPos - vFragPos);
            float diff = max(dot(N, L), 0.0);
            vec3 diffuse = diffuseTex * diff * uLightColor;

            // 镜面高光（Phong）。
            vec3 V = normalize(uViewPos - vFragPos);
            vec3 R = reflect(-L, N);
            float spec = pow(max(dot(V, R), 0.0), uMaterial.shininess);
            vec3 specular = specularTex * spec * uLightColor;

            vec3 result = ambient + diffuse + specular;
            FragColor = vec4(result, 1.0);
        }
    )";

        return gfx::buildShaderProgram(vsSrc, fsSrc, "L10");
}

GLuint buildLampProgram() {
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
        uniform vec3 uLightColor;
        void main() {
            FragColor = vec4(uLightColor, 1.0);
        }
    )";

        return gfx::buildShaderProgram(vsSrc, fsSrc, "L10");
}

/// 程序生成彩色棋盘格，用作漫反射贴图。
GLuint makeDiffuseMap() {
    const int size = 256, cells = 4, cellSize = size / cells;
    std::vector<unsigned char> data(size * size * 3);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const int cx = x / cellSize, cy = y / cellSize;
            const int idx = (y * size + x) * 3;
            if ((cx + cy) % 2 == 0) {
                // 暖橙色。
                data[idx + 0] = 255; data[idx + 1] = 128; data[idx + 2] = 50;
            } else {
                // 冷蓝色。
                data[idx + 0] = 50; data[idx + 1] = 128; data[idx + 2] = 255;
            }
        }
    }
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, size, size, 0,
                 GL_RGB, GL_UNSIGNED_BYTE, data.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glGenerateMipmap(GL_TEXTURE_2D);
    return tex;
}

/// 程序生成高光贴图：深色背景上的一条亮十字。
GLuint makeSpecularMap() {
    const int size = 256;
    const int thick = size / 8;
    std::vector<unsigned char> data(size * size * 3);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const int idx = (y * size + x) * 3;
            // 亮的竖条。
            const bool vert = std::abs(x - size / 2) < thick / 2;
            // 亮的横条。
            const bool horiz = std::abs(y - size / 2) < thick / 2;
            const unsigned char v = (vert || horiz) ? 255 : 0;
            data[idx + 0] = v; data[idx + 1] = v; data[idx + 2] = v;
        }
    }
    GLuint tex = 0;
    glGenTextures(1, &tex);
    // 把 `tex` 设置为「当前激活的 2D 纹理」，后续所有 `glTexXXX` 函数都会操作这个纹理。
    glBindTexture(GL_TEXTURE_2D, tex);
    // 分配 GPU 显存 + 把 CPU 的图片拷贝到显卡
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, size, size, 0,
                 GL_RGB, GL_UNSIGNED_BYTE, data.data());
    // 给已经绑定好的纹理设置采样 / 包装 / 边界等整数型配置参数
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glGenerateMipmap(GL_TEXTURE_2D);
    return tex;
}

}  // namespace

int main() {
    gfx::Window window({"L10 — Lighting Maps", 1280, 720});
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    gfx::Mesh cube(gfx::geometry::cube(1.0f), "cube");
    gfx::Mesh lamp(gfx::geometry::cube(1.2f), "lamp");

    const GLuint program     = buildProgram();
    const GLuint lampProgram = buildLampProgram();

    const GLuint diffuseTex  = makeDiffuseMap();
    const GLuint specularTex = makeSpecularMap();

    const GLint locModel      = glGetUniformLocation(program, "uModel");
    const GLint locView       = glGetUniformLocation(program, "uView");
    const GLint locProj       = glGetUniformLocation(program, "uProjection");
    const GLint locLightPos   = glGetUniformLocation(program, "uLightPos");
    const GLint locLightColor = glGetUniformLocation(program, "uLightColor");
    const GLint locViewPos    = glGetUniformLocation(program, "uViewPos");
    const GLint locMatDiffuse = glGetUniformLocation(program, "uMaterial.diffuse");
    const GLint locMatSpecular= glGetUniformLocation(program, "uMaterial.specular");
    const GLint locMatShininess = glGetUniformLocation(program, "uMaterial.shininess");

    const GLint locLampModel = glGetUniformLocation(lampProgram, "uModel");
    const GLint locLampView  = glGetUniformLocation(lampProgram, "uView");
    const GLint locLampProj  = glGetUniformLocation(lampProgram, "uProjection");
    const GLint locLampColor = glGetUniformLocation(lampProgram, "uLightColor");

    gfx::Camera camera(glm::vec3(0.0f, 0.0f, 5.0f));
    camera.setMovementSpeed(4.0f);

    double lastX = window.width() / 2.0;
    double lastY = window.height() / 2.0;
    bool firstMouse = true;

    window.setKeyCallback([&](int key, int, int action, int) {
        if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS) {
            glfwSetWindowShouldClose(glfwGetCurrentContext(), GLFW_TRUE);
        }
    });

    window.setMouseMoveCallback([&](double x, double y) {
        if (firstMouse) { lastX = x; lastY = y; firstMouse = false; return; }
        camera.processMouse(static_cast<float>(x - lastX),
                            static_cast<float>(lastY - y));
        lastX = x; lastY = y;
    });

    window.setScrollCallback([&](double, double yoffset) {
        camera.processScroll(static_cast<float>(yoffset));
    });

    float totalTime = 0.0f;

    window.setFrameCallback([&](float dt) {
        totalTime += dt;

        gfx::Camera::Movement m = gfx::Camera::Movement::None;
        if (glfwGetKey(window.handle(), GLFW_KEY_W) == GLFW_PRESS) m |= gfx::Camera::Movement::Forward;
        if (glfwGetKey(window.handle(), GLFW_KEY_S) == GLFW_PRESS) m |= gfx::Camera::Movement::Back;
        if (glfwGetKey(window.handle(), GLFW_KEY_A) == GLFW_PRESS) m |= gfx::Camera::Movement::Left;
        if (glfwGetKey(window.handle(), GLFW_KEY_D) == GLFW_PRESS) m |= gfx::Camera::Movement::Right;
        if (glfwGetKey(window.handle(), GLFW_KEY_SPACE) == GLFW_PRESS) m |= gfx::Camera::Movement::Up;
        if (glfwGetKey(window.handle(), GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS) m |= gfx::Camera::Movement::Down;
        camera.processKeyboard(m, dt);

        const glm::mat4 view = camera.viewMatrix();
        const glm::mat4 projection = camera.projectionMatrix(window.aspect());

        const float lightRadius = 3.0f;
        glm::vec3 lightPos(lightRadius * std::cos(totalTime),
                           2.0f,
                           lightRadius * std::sin(totalTime));
        const glm::vec3 lightColor(1.0f);

        // --- 绘制被照亮的立方体 -------------------------------------------
        glUseProgram(program);
        glUniformMatrix4fv(locView, 1, GL_FALSE, glm::value_ptr(view));
        glUniformMatrix4fv(locProj, 1, GL_FALSE, glm::value_ptr(projection));

        // 漫反射贴图绑到单元 0，高光贴图绑到单元 1。
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, diffuseTex);
        glUniform1i(locMatDiffuse, 0);

        // 切换当前工作的纹理单元，后面的 `glBindTexture` 都会作用在刚刚激活的这个单元上。
        glActiveTexture(GL_TEXTURE1);
        // 把你加载好的漫反射纹理，挂载到刚才激活的 `GL_TEXTURE1` 纹理单元上。
        glBindTexture(GL_TEXTURE_2D, specularTex);
        // 给着色器的采样器变量赋值 `1`，告诉它去纹理单元 1 取图
        glUniform1i(locMatSpecular, 1);

        glUniform1f(locMatShininess, 64.0f);

        glm::mat4 model = glm::mat4(1.0f);
        glUniformMatrix4fv(locModel, 1, GL_FALSE, glm::value_ptr(model));
        glUniform3fv(locLightPos, 1, glm::value_ptr(lightPos));
        glUniform3fv(locLightColor, 1, glm::value_ptr(lightColor));
        glUniform3fv(locViewPos, 1, glm::value_ptr(camera.position()));
        cube.draw();

        // --- 绘制“灯泡”小立方体 ------------------------------------------
        glUseProgram(lampProgram);
        glUniformMatrix4fv(locLampView, 1, GL_FALSE, glm::value_ptr(view));
        glUniformMatrix4fv(locLampProj, 1, GL_FALSE, glm::value_ptr(projection));
        model = glm::translate(glm::mat4(1.0f), lightPos);
        model = glm::scale(model, glm::vec3(0.2f));
        glUniformMatrix4fv(locLampModel, 1, GL_FALSE, glm::value_ptr(model));
        glUniform3fv(locLampColor, 1, glm::value_ptr(lightColor));
        lamp.draw();
    });

    window.run();
    glDeleteTextures(1, &diffuseTex);
    glDeleteTextures(1, &specularTex);
    glDeleteProgram(program);
    glDeleteProgram(lampProgram);
    return 0;
}
