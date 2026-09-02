// =============================================================================
// 第 09 课 — 材质
// =============================================================================
//
// 学习目标：
//   * 把“光源的属性”与“物体表面的属性”分离开来。
//   * 定义材质结构体：ambient、diffuse、specular、shininess。
//   * 通过 uniform 把整个结构体上传到着色器中使用。
//
// 为什么要用结构体？
//   真实材质有很多参数。把它们打包成一个 GLSL 结构体，
//   能让着色器保持可读、C++ 侧也保持整洁：
//
//     struct Material {
//         vec3 ambient;
//         vec3 diffuse;
//         vec3 specular;
//         float shininess;
//     };
//
//   每个字段对应一个从 CPU 设置的 uniform。更换材质（比如塑料换成金属）
//   只需要改几次 uniform 赋值，而不用改写着色器。
//
// 动手试试：
//   光源绕立方体旋转。在 C++ 中调整材质的 shininess 或 specular 颜色，
//   观察高光的变化——shininess 越大，高光越集中锐利；越小则越发散。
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
            vFragPos = vec3(uModel * vec4(aPos, 1.0));
            vNormal = mat3(uModel) * aNormal;
            gl_Position = uProjection * uView * uModel * vec4(aPos, 1.0);
        }
    )";
    const std::string fsSrc = R"(
        #version 460 core
        in vec3 vFragPos;
        in vec3 vNormal;

        out vec4 FragColor;

        struct Material {
            vec3  ambient;
            vec3  diffuse;
            vec3  specular;
            float shininess;
        };

        uniform Material uMaterial;
        uniform vec3     uLightPos;
        uniform vec3     uLightColor;
        uniform vec3     uViewPos;

        void main() {
            // 环境光。
            vec3 ambient = uMaterial.ambient * uLightColor;

            // 漫反射。
            vec3 N = normalize(vNormal);
            vec3 L = normalize(uLightPos - vFragPos);
            float diff = max(dot(N, L), 0.0);
            vec3 diffuse = uMaterial.diffuse * diff * uLightColor;

            // 镜面高光（Phong）。
            vec3 V = normalize(uViewPos - vFragPos);
            vec3 R = reflect(-L, N);
            float spec = pow(max(dot(V, R), 0.0), uMaterial.shininess);
            vec3 specular = uMaterial.specular * spec * uLightColor;

            vec3 result = ambient + diffuse + specular;
            FragColor = vec4(result, 1.0);
        }
    )";

        return gfx::buildShaderProgram(vsSrc, fsSrc, "L09");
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

        return gfx::buildShaderProgram(vsSrc, fsSrc, "L09");
}

}  // namespace

int main() {
    gfx::Window window({"L09 — Materials", 1280, 720});
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    gfx::Mesh cube(gfx::geometry::cube(1.0f), "cube");
    gfx::Mesh lamp(gfx::geometry::cube(0.2f), "lamp");

    const GLuint program     = buildProgram();
    const GLuint lampProgram = buildLampProgram();

    const GLint locModel      = glGetUniformLocation(program, "uModel");
    const GLint locView       = glGetUniformLocation(program, "uView");
    const GLint locProj       = glGetUniformLocation(program, "uProjection");
    const GLint locLightPos   = glGetUniformLocation(program, "uLightPos");
    const GLint locLightColor = glGetUniformLocation(program, "uLightColor");
    const GLint locViewPos    = glGetUniformLocation(program, "uViewPos");

    const GLint locLampModel = glGetUniformLocation(lampProgram, "uModel");
    const GLint locLampView  = glGetUniformLocation(lampProgram, "uView");
    const GLint locLampProj  = glGetUniformLocation(lampProgram, "uProjection");
    const GLint locLampColor = glGetUniformLocation(lampProgram, "uLightColor");

    // --- 材质 uniform 的位置（结构体字段逐一定位）-------------------------
    const GLint locMatAmbient   = glGetUniformLocation(program, "uMaterial.ambient");
    const GLint locMatDiffuse   = glGetUniformLocation(program, "uMaterial.diffuse");
    const GLint locMatSpecular  = glGetUniformLocation(program, "uMaterial.specular");
    const GLint locMatShininess = glGetUniformLocation(program, "uMaterial.shininess");

    // 材质：一种偏青色的塑料感。为简单起见令 ambient 与 diffuse 相同。
    const glm::vec3 matAmbient  (1.0f, 0.5f, 0.31f);
    const glm::vec3 matDiffuse  (1.0f, 0.5f, 0.31f);
    const glm::vec3 matSpecular (0.5f);
    const float     matShininess = 32.0f;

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

        glm::mat4 model = glm::mat4(1.0f);
        glUniformMatrix4fv(locModel, 1, GL_FALSE, glm::value_ptr(model));
        glUniform3fv(locLightPos, 1, glm::value_ptr(lightPos));
        glUniform3fv(locLightColor, 1, glm::value_ptr(lightColor));
        glUniform3fv(locViewPos, 1, glm::value_ptr(camera.position()));

        glUniform3fv(locMatAmbient, 1, glm::value_ptr(matAmbient));
        glUniform3fv(locMatDiffuse, 1, glm::value_ptr(matDiffuse));
        glUniform3fv(locMatSpecular, 1, glm::value_ptr(matSpecular));
        glUniform1f(locMatShininess, matShininess);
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
    glDeleteProgram(program);
    glDeleteProgram(lampProgram);
    return 0;
}
