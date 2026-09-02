// =============================================================================
// 第 08 课 — 基础光照（Phong 模型）
// =============================================================================
//
// 学习目标：
//   * 实现 Phong 光照模型：
//       环境光 ambient + 漫反射 diffuse + 镜面高光 specular = 最终颜色
//   * 理解每一项的含义：
//       - Ambient  环境光：常量基础亮度，让背光面不至于死黑。
//       - Diffuse  漫反射：朗伯定律——亮度与 dot(normal, lightDir) 成正比。
//       - Specular 镜面高光：高光，取决于反射光方向与视线方向的夹角。
//   * 在光源位置画一个小小的“灯泡”立方体。
//
// Phong 公式（每个颜色通道独立计算）：
//
//   ambient  = k_a * lightColor
//   diffuse  = k_d * max(dot(N, L), 0) * lightColor
//   specular = k_s * pow(max(dot(R, V), 0), shininess) * lightColor
//
//   其中：
//     N = 表面法线（单位向量）
//     L = 表面指向光源的方向（单位向量）
//     R = reflect(-L, N) —— 光的反射方向
//     V = 表面指向观察者的方向
//
//   Blinn-Phong 使用半程向量 H = normalize(L + V)，计算更便宜，
//   观感略有不同。本课使用经典的 Phong 模型。
//
// 动手试试：
//   光源绕着立方体旋转。用 WASD + 鼠标移动相机，观察漫反射项如何让
//   背对光源的面变暗，以及镜面高光如何在表面上移动。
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

        out vec3 vFragPos;
        out vec3 vNormal;

        uniform mat4 uModel;
        uniform mat4 uView;
        uniform mat4 uProjection;

        void main() {
            // 世界空间下的片元位置（用于后面计算 L、V、R）。
            vFragPos = vec3(uModel * vec4(aPos, 1.0));
            // 把法线旋转到世界空间（均匀缩放时这样写即可）。
            vNormal = mat3(uModel) * aNormal;
            gl_Position = uProjection * uView * uModel * vec4(aPos, 1.0);
        }
    )";
    const std::string fsSrc = R"(
        #version 460 core
        in vec3 vFragPos;
        in vec3 vNormal;

        out vec4 FragColor;

        uniform vec3  uObjectColor;
        uniform vec3  uLightColor;
        uniform vec3  uLightPos;
        uniform vec3  uViewPos;

        void main() {
            // --- 环境光 Ambient -------------------------------------------
            float ambientStrength = 0.1;
            vec3 ambient = ambientStrength * uLightColor;

            // --- 漫反射 Diffuse -------------------------------------------
            vec3 N = normalize(vNormal);
            vec3 L = normalize(uLightPos - vFragPos);
            float diff = max(dot(N, L), 0.0);
            vec3 diffuse = diff * uLightColor;

            // --- 镜面高光 Specular（Phong）--------------------------------
            float specularStrength = 0.5;
            vec3 V = normalize(uViewPos - vFragPos);
            vec3 R = reflect(-L, N);
            float spec = pow(max(dot(V, R), 0.0), 32.0);
            vec3 specular = specularStrength * spec * uLightColor;

            vec3 result = (ambient + diffuse + specular) * uObjectColor;
            FragColor = vec4(result, 1.0);
        }
    )";

        return gfx::buildShaderProgram(vsSrc, fsSrc, "L08");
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

        return gfx::buildShaderProgram(vsSrc, fsSrc, "L08");
}

}  // namespace

int main() {
    gfx::Window window({"L08 — Basic Lighting", 1280, 720});
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    gfx::Mesh cube(gfx::geometry::cube(1.0f), "cube");
    gfx::Mesh lamp(gfx::geometry::cube(0.2f), "lamp");

    const GLuint program     = buildProgram();
    const GLuint lampProgram = buildLampProgram();

    const GLint locModel      = glGetUniformLocation(program, "uModel");
    const GLint locView       = glGetUniformLocation(program, "uView");
    const GLint locProj       = glGetUniformLocation(program, "uProjection");
    const GLint locObjectColor= glGetUniformLocation(program, "uObjectColor");
    const GLint locLightColor = glGetUniformLocation(program, "uLightColor");
    const GLint locLightPos   = glGetUniformLocation(program, "uLightPos");
    const GLint locViewPos    = glGetUniformLocation(program, "uViewPos");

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

        // --- 光源绕原点旋转 ----------------------------------------------
        const float lightRadius = 3.0f;
        glm::vec3 lightPos(lightRadius * std::cos(totalTime),
                           2.0f,
                           lightRadius * std::sin(totalTime));
        const glm::vec3 lightColor(1.0f);
        const glm::vec3 objectColor(1.0f, 0.5f, 0.31f);

        // --- 绘制被照亮的立方体 -------------------------------------------
        glUseProgram(program);
        glUniformMatrix4fv(locView, 1, GL_FALSE, glm::value_ptr(view));
        glUniformMatrix4fv(locProj, 1, GL_FALSE, glm::value_ptr(projection));

        glm::mat4 model = glm::mat4(1.0f);
        glUniformMatrix4fv(locModel, 1, GL_FALSE, glm::value_ptr(model));
        glUniform3fv(locObjectColor, 1, glm::value_ptr(objectColor));
        glUniform3fv(locLightColor, 1, glm::value_ptr(lightColor));
        glUniform3fv(locLightPos, 1, glm::value_ptr(lightPos));
        glUniform3fv(locViewPos, 1, glm::value_ptr(camera.position()));
        cube.draw();

        // --- 在光源位置绘制“灯泡”小立方体 --------------------------------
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
    // 删除 GPU 上的着色器程序对象，释放显存 / 驱动资源
    glDeleteProgram(program);
    glDeleteProgram(lampProgram);
    return 0;
}
