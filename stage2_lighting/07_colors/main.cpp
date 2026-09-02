// =============================================================================
// 第 07 课 — 颜色
// =============================================================================
//
// 学习目标：
//   * 理解颜色乘法：最终颜色 = 光源颜色 lightColor × 物体颜色 objectColor。
//   * 观察彩色光源如何“染”彩色表面。
//   * 搭好本阶段后续课程都要复用的光照管线框架。
//
// 背后的数学：
//   光照射到物体表面时，表面会吸收一部分波长、反射另一部分波长。
//   我们用“逐分量相乘”来近似这个过程：
//
//     result.r = light.r * object.r
//     result.g = light.g * object.g
//     result.b = light.b * object.b
//
//   红色光 (1, 0, 0) 照在绿色物体 (0, 1, 0) 上 → 黑色 (0, 0, 0)：
//   绿色表面把红光全部吸收了，而光里又没有绿色分量可以反射。
//
// 动手试试：
//   观察光的颜色在红、绿、蓝、白之间循环变化。修改 `uObjectColor`
//   改变立方体的固有色，看看不同光色下结果如何变化。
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

#include <cstdio>

namespace {

GLuint buildProgram() {
    const std::string vsSrc = R"(
        #version 460 core
        layout (location = 0) in vec3 aPos;
        layout (location = 1) in vec3 aNormal;

        out vec3 vNormal;

        uniform mat4 uModel;
        uniform mat4 uView;
        uniform mat4 uProjection;

        void main() {
            // 法线定义在局部空间，模型矩阵可能把它旋转走。
            // 只做均匀缩放时可以直接用 mat3(uModel) 变换。
            // 这里先原样传出，在片元着色器里再做归一化。
            vNormal = mat3(uModel) * aNormal;
            gl_Position = uProjection * uView * uModel * vec4(aPos, 1.0);
        }
    )";
    const std::string fsSrc = R"(
        #version 460 core
        in vec3 vNormal;
        out vec4 FragColor;

        uniform vec3 uObjectColor;
        uniform vec3 uLightColor;

        void main() {
            // 逐分量相乘：光源颜色 × 表面颜色。
            vec3 color = uLightColor * uObjectColor;
            FragColor = vec4(color, 1.0);
        }
    )";

    return gfx::buildShaderProgram(vsSrc, fsSrc, "L07");
}

}  // namespace

int main() {
    gfx::Window window({"L07 — Colors", 1280, 720});
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    gfx::Mesh cube(gfx::geometry::cube(1.0f), "cube");

    const GLuint program = buildProgram();
    const GLint locModel       = glGetUniformLocation(program, "uModel");
    const GLint locView        = glGetUniformLocation(program, "uView");
    const GLint locProj        = glGetUniformLocation(program, "uProjection");
    const GLint locObjectColor = glGetUniformLocation(program, "uObjectColor");
    const GLint locLightColor  = glGetUniformLocation(program, "uLightColor");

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

        glUseProgram(program);

        const glm::mat4 view = camera.viewMatrix();
        const glm::mat4 projection = camera.projectionMatrix(window.aspect());
        glUniformMatrix4fv(locView, 1, GL_FALSE, glm::value_ptr(view));
        glUniformMatrix4fv(locProj, 1, GL_FALSE, glm::value_ptr(projection));

        // --- 用正弦曲线让光的颜色随时间变化 -----------------------------
        glm::vec3 lightColor;
        lightColor.r = std::sin(totalTime * 2.0f) * 0.5f + 0.5f;
        lightColor.g = std::sin(totalTime * 0.7f) * 0.5f + 0.5f;
        lightColor.b = std::sin(totalTime * 1.3f) * 0.5f + 0.5f;

        const glm::vec3 objectColor(1.0f, 0.5f, 0.31f);
        glUniform3fv(locObjectColor, 1, glm::value_ptr(objectColor));
        glUniform3fv(locLightColor, 1, glm::value_ptr(lightColor));

        // 让立方体缓慢旋转，方便观察染色效果。
        glm::mat4 model = glm::rotate(glm::mat4(1.0f),
                                      totalTime * 0.5f,
                                      glm::vec3(1.0f, 0.3f, 0.5f));
        glUniformMatrix4fv(locModel, 1, GL_FALSE, glm::value_ptr(model));
        cube.draw();
    });

    window.run();
    glDeleteProgram(program);
    return 0;
}
