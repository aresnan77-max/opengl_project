// =============================================================================
// 第 11 课 — 投光体（三种光源）
// =============================================================================
//
// 学习目标：
//   * 实现三种光源：
//       1. 平行光 Directional light（如太阳——没有位置，只有方向）
//       2. 点光源 Point light（向所有方向发光的灯泡，
//          亮度随距离衰减）
//       3. 聚光灯 Spotlight（锥形光束——有位置、有方向，
//          还有一个截止角）
//   * 理解点光源的衰减公式：
//
//       F_att = 1.0 / (Kc + Kl * d + Kq * d^2)
//
//     其中 d 是片元到光源的距离，Kc/Kl/Kq 分别是
//     常数项/一次项/二次项衰减系数。
//
//   * 理解聚光灯的光锥计算：
//
//       cosTheta = dot(L, normalize(spotDir))
//       intensity = clamp((cosTheta - cosOuter) / (cosInner - cosOuter), 0, 1)
//
//     用内/外两个截止角形成柔和边缘，让光锥平滑淡出。
//
// 动手试试：
//   三种光源在着色器中同时生效。聚光灯跟随相机位置、朝相机视线方向照射，
//   在立方体群中飞行时就有“手电筒”的效果。可以把某个 CalcXxxLight
//   的调用注释掉，单独观察每种光源的贡献。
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

#include <array>
#include <cstdio>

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

        uniform vec3 uViewPos;

        // --- 平行光 -----------------------------------------------------
        struct DirLight {
            vec3 direction;
            vec3 ambient;
            vec3 diffuse;
            vec3 specular;
        };
        uniform DirLight uDirLight;

        // --- 点光源 -----------------------------------------------------
        struct PointLight {
            vec3 position;
            vec3 ambient;
            vec3 diffuse;
            vec3 specular;

            float constant;
            float linear;
            float quadratic;
        };
        #define NR_POINT_LIGHTS 4
        uniform PointLight uPointLights[NR_POINT_LIGHTS];

        // --- 聚光灯 -----------------------------------------------------
        struct SpotLight {
            vec3  position;
            vec3  direction;
            float cutOff;
            float outerCutOff;

            float constant;
            float linear;
            float quadratic;

            vec3 ambient;
            vec3 diffuse;
            vec3 specular;
        };
        uniform SpotLight uSpotLight;

        // --- 每种光源的单独计算 ------------------------------------------
        vec3 CalcDirLight(DirLight light, vec3 N, vec3 V) {
            vec3 L = normalize(-light.direction);
            float diff = max(dot(N, L), 0.0);
            vec3 R = reflect(-L, N);
            float spec = pow(max(dot(V, R), 0.0), 32.0);
            return light.ambient + light.diffuse * diff + light.specular * spec;
        }

        vec3 CalcPointLight(PointLight light, vec3 N, vec3 V, vec3 fragPos) {
            vec3 L = normalize(light.position - fragPos);
            float diff = max(dot(N, L), 0.0);
            vec3 R = reflect(-L, N);
            float spec = pow(max(dot(V, R), 0.0), 32.0);
            float distance = length(light.position - fragPos);
            float attenuation = 1.0 / (light.constant
                                       + light.linear * distance
                                       + light.quadratic * distance * distance);
            return (light.ambient + light.diffuse * diff + light.specular * spec)
                   * attenuation;
        }

        vec3 CalcSpotLight(SpotLight light, vec3 N, vec3 V, vec3 fragPos) {
            vec3 L = normalize(light.position - fragPos);
            float diff = max(dot(N, L), 0.0);
            vec3 R = reflect(-L, N);
            float spec = pow(max(dot(V, R), 0.0), 32.0);

            // 聚光灯强度（内锥与外锥之间平滑过渡的软边缘）。
            float cosTheta = dot(L, normalize(-light.direction));
            float epsilon = light.cutOff - light.outerCutOff;
            float intensity = clamp((cosTheta - light.outerCutOff) / epsilon, 0.0, 1.0);

            float distance = length(light.position - fragPos);
            float attenuation = 1.0 / (light.constant
                                       + light.linear * distance
                                       + light.quadratic * distance * distance);

            return (light.ambient
                    + light.diffuse  * diff  * intensity
                    + light.specular * spec  * intensity) * attenuation;
        }

        void main() {
            vec3 N = normalize(vNormal);
            vec3 V = normalize(uViewPos - vFragPos);

            vec3 result = vec3(0.0);
            // 平行光。
            result += CalcDirLight(uDirLight, N, V);
            // 点光源。
            for (int i = 0; i < NR_POINT_LIGHTS; ++i) {
                result += CalcPointLight(uPointLights[i], N, V, vFragPos);
            }
            // 聚光灯（跟随相机的手电筒）。
            result += CalcSpotLight(uSpotLight, N, V, vFragPos);

            FragColor = vec4(result, 1.0);
        }
    )";

        return gfx::buildShaderProgram(vsSrc, fsSrc, "L11");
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

        return gfx::buildShaderProgram(vsSrc, fsSrc, "L11");
    }
} // namespace

int main() {
    gfx::Window window({"L11 — Light Casters", 1280, 720});
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    gfx::Mesh cube(gfx::geometry::cube(1.0f), "cube");
    gfx::Mesh lamp(gfx::geometry::cube(0.2f), "lamp");

    const GLuint program = buildProgram();
    const GLuint lampProgram = buildLampProgram();

    const GLint locLampModel = glGetUniformLocation(lampProgram, "uModel");
    const GLint locLampView = glGetUniformLocation(lampProgram, "uView");
    const GLint locLampProj = glGetUniformLocation(lampProgram, "uProjection");
    const GLint locLampColor = glGetUniformLocation(lampProgram, "uLightColor");

    // 10 个立方体位置，组成一小片场景。
    const std::array<glm::vec3, 10> cubePositions = {
        {
            {0.0f, 0.0f, 0.0f},
            {2.0f, 5.0f, -15.0f},
            {-1.5f, -2.2f, -2.5f},
            {-3.8f, -2.0f, -12.3f},
            {2.4f, -0.4f, -3.5f},
            {-1.7f, 3.0f, -7.5f},
            {1.3f, -2.0f, -2.5f},
            {1.5f, 2.0f, -2.5f},
            {1.5f, 0.2f, -1.5f},
            {-1.3f, 1.0f, -1.5f},
        }
    };

    // 4 个点光源的位置。
    const std::array<glm::vec3, 4> pointLightPositions = {
        {
            {0.7f, 0.2f, 2.0f},
            {2.3f, -3.3f, -4.0f},
            {-4.0f, 2.0f, -12.0f},
            {0.0f, 0.0f, -3.0f},
        }
    };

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
        if (firstMouse) {
            lastX = x;
            lastY = y;
            firstMouse = false;
            return;
        }
        camera.processMouse(static_cast<float>(x - lastX),
                            static_cast<float>(lastY - y));
        lastX = x;
        lastY = y;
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

        // --- uniform 位置（每帧查询一次）---------------------------------
        glUseProgram(program);

        const GLint locModel = glGetUniformLocation(program, "uModel");
        const GLint locView = glGetUniformLocation(program, "uView");
        const GLint locProj = glGetUniformLocation(program, "uProjection");
        const GLint locViewPos = glGetUniformLocation(program, "uViewPos");

        glUniformMatrix4fv(locView, 1, GL_FALSE, glm::value_ptr(view));
        glUniformMatrix4fv(locProj, 1, GL_FALSE, glm::value_ptr(projection));
        glUniform3fv(locViewPos, 1, glm::value_ptr(camera.position()));

        // --- 平行光（太阳）-----------------------------------------------
        glUniform3f(glGetUniformLocation(program, "uDirLight.direction"),
                    -0.2f, -1.0f, -0.3f);
        glUniform3f(glGetUniformLocation(program, "uDirLight.ambient"),
                    0.05f, 0.05f, 0.05f);
        glUniform3f(glGetUniformLocation(program, "uDirLight.diffuse"),
                    0.4f, 0.4f, 0.4f);
        glUniform3f(glGetUniformLocation(program, "uDirLight.specular"),
                    0.5f, 0.5f, 0.5f);

        // --- 点光源（共 4 盏）---------------------------------------------
        const std::array<glm::vec3, 4> pointLightColors = {
            {
                {1.0f, 0.0f, 0.0f}, // 红
                {0.0f, 1.0f, 0.0f}, // 绿
                {0.0f, 0.0f, 1.0f}, // 蓝
                {1.0f, 1.0f, 0.0f}, // 黄
            }
        };
        // CPU 端循环给着色器里的「4 个点光源结构体数组」赋值
        for (int i = 0; i < 4; ++i) {
            char buf[64];
            std::snprintf(buf, sizeof(buf), "uPointLights[%d].position", i);
            glUniform3fv(glGetUniformLocation(program, buf), 1,
                         glm::value_ptr(pointLightPositions[i]));
            std::snprintf(buf, sizeof(buf), "uPointLights[%d].ambient", i);
            glUniform3fv(glGetUniformLocation(program, buf), 1,
                         glm::value_ptr(pointLightColors[i] * 0.05f));
            std::snprintf(buf, sizeof(buf), "uPointLights[%d].diffuse", i);
            glUniform3fv(glGetUniformLocation(program, buf), 1,
                         glm::value_ptr(pointLightColors[i] * 0.8f));
            std::snprintf(buf, sizeof(buf), "uPointLights[%d].specular", i);
            glUniform3fv(glGetUniformLocation(program, buf), 1,
                         glm::value_ptr(pointLightColors[i]));
            std::snprintf(buf, sizeof(buf), "uPointLights[%d].constant", i);
            glUniform1f(glGetUniformLocation(program, buf), 1.0f);
            std::snprintf(buf, sizeof(buf), "uPointLights[%d].linear", i);
            glUniform1f(glGetUniformLocation(program, buf), 0.09f);
            std::snprintf(buf, sizeof(buf), "uPointLights[%d].quadratic", i);
            glUniform1f(glGetUniformLocation(program, buf), 0.032f);
        }

        // --- 聚光灯（跟随相机的手电筒）-----------------------------------
        glUniform3fv(glGetUniformLocation(program, "uSpotLight.position"), 1,
                     glm::value_ptr(camera.position()));
        glUniform3fv(glGetUniformLocation(program, "uSpotLight.direction"), 1,
                     glm::value_ptr(camera.front()));
        glUniform1f(glGetUniformLocation(program, "uSpotLight.cutOff"),
                    glm::cos(glm::radians(12.5f)));
        glUniform1f(glGetUniformLocation(program, "uSpotLight.outerCutOff"),
                    glm::cos(glm::radians(17.5f)));
        glUniform1f(glGetUniformLocation(program, "uSpotLight.constant"), 1.0f);
        glUniform1f(glGetUniformLocation(program, "uSpotLight.linear"), 0.09f);
        glUniform1f(glGetUniformLocation(program, "uSpotLight.quadratic"), 0.032f);
        glUniform3f(glGetUniformLocation(program, "uSpotLight.ambient"),
                    0.0f, 0.0f, 0.0f);
        glUniform3f(glGetUniformLocation(program, "uSpotLight.diffuse"),
                    1.0f, 1.0f, 1.0f);
        glUniform3f(glGetUniformLocation(program, "uSpotLight.specular"),
                    1.0f, 1.0f, 1.0f);

        // --- 绘制所有立方体 ----------------------------------------------
        for (size_t i = 0; i < cubePositions.size(); ++i) {
            glm::mat4 model = glm::translate(glm::mat4(1.0f), cubePositions[i]);
            const float angle = glm::radians(20.0f * static_cast<float>(i));
            model = glm::rotate(model, angle, glm::vec3(1.0f, 0.3f, 0.5f));
            glUniformMatrix4fv(locModel, 1, GL_FALSE, glm::value_ptr(model));
            cube.draw();
        }

        // --- 在每个点光源位置绘制“灯泡”小立方体 --------------------------
        glUseProgram(lampProgram);
        glUniformMatrix4fv(locLampView, 1, GL_FALSE, glm::value_ptr(view));
        glUniformMatrix4fv(locLampProj, 1, GL_FALSE, glm::value_ptr(projection));
        for (size_t i = 0; i < pointLightPositions.size(); ++i) {
            glm::mat4 model = glm::translate(glm::mat4(1.0f), pointLightPositions[i]);
            model = glm::scale(model, glm::vec3(0.2f));
            glUniformMatrix4fv(locLampModel, 1, GL_FALSE, glm::value_ptr(model));
            glUniform3fv(locLampColor, 1, glm::value_ptr(pointLightColors[i]));
            lamp.draw();
        }
    });

    window.run();
    glDeleteProgram(program);
    glDeleteProgram(lampProgram);
    return 0;
}

// std::snprintf(buf, sizeof(buf), "uPointLights[%d].position", i) 各参数含义:
// buf:输出缓冲区,格式化后的字符串会被写入这个 char[64] 数组
// sizeof(buf):缓冲区大小(这里是64字节)。snprintf 最多只会写入这么多字节(包括结尾的 '\0'),防止缓冲区溢出，这也是它比 sprintf 更安全的原因
// "uPointLights[%d].position":格式化字符串,其中 %d 是占位符,会被后面的参数替换成十进制整数
// i:要替换到 %d 位置的整数值