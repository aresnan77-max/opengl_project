// =============================================================================
// 第 12 课 — 多光源
// =============================================================================
//
// 学习目标：
//   * 把所有光源类型组合到同一个场景中：
//       - 1 个平行光（太阳）
//       - 4 个点光源（散布各处的彩色灯泡）
//       - 1 个聚光灯（跟随相机的手电筒）
//   * 应用漫反射 + 高光贴图，让每个表面逐像素地响应光照。
//   * 观察多个光源在片元着色器中如何“相加叠加”。
//
// 光照公式回顾：
//   最终颜色 = dirLight + Σ pointLights[i] + spotLight
//
//   每个光源都贡献 ambient + diffuse + specular 三项，并乘以各自的
//   衰减（点光源/聚光灯）。聚光灯还要额外乘以光锥强度。
//   所有贡献直接相加——所以光源一多，场景很容易过曝。
//
// 动手试试：
//   用 WASD + 鼠标在立方体群中飞行，手电筒会指向你看的方向。
//   4 个彩色点光源会给附近的立方体染上颜色。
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

        // --- 每种光源的计算函数 ------------------------------------------
        // 每个 Calc*Light() 实现的都是同一个三项 Phong 模型
        // （ambient + diffuse + specular），区别只在于叠加在上面的
        // “这束光能照到这个片元多少”的规则：
        //   DirLight   —— 完全不衰减（像阳光：处处相同）
        //   PointLight —— 按近似 1/距离² 的公式衰减
        //   SpotLight  —— 衰减之外再乘一个边缘渐隐的光锥掩码
        vec3 CalcDirLight(DirLight light, vec3 N, vec3 V, vec3 diffMap, vec3 specMap) {
            // L = 从表面指向光源的方向。平行光的 `direction` 定义的是
            // 光线传播的方向（比如“向下偏侧”），所以取反就得到
            // 指向光源的方向。
            vec3 L = normalize(-light.direction);
            // 漫反射：表面正对光源的程度。表面正对光源时 dot(N,L) 为 1，
            // 侧对或背对时为 0 或负数——max(...,0) 把背光面裁成 0
            // （全黑），而不是出现“负亮度”。
            float diff = max(dot(N, L), 0.0);
            // 镜面高光：视线方向与光的镜面反射方向 R 有多接近。
            // 指数为 `shininess`，值越大高光越集中，材质越像抛光表面。
            vec3 R = reflect(-L, N);
            float spec = pow(max(dot(V, R), 0.0), uMaterial.shininess);
            return (light.ambient * diffMap
                    + light.diffuse  * diff * diffMap
                    + light.specular * spec * specMap);
        }

        vec3 CalcPointLight(PointLight light, vec3 N, vec3 V, vec3 fragPos,
                            vec3 diffMap, vec3 specMap) {
            // 与平行光不同，点光源有实际位置，所以 L 必须逐片元计算为
            // “从当前片元指向光源位置”，并且需要随距离衰减——
            // 真实的光在传播中会扩散、变弱。
            vec3 L = normalize(light.position - fragPos);
            float diff = max(dot(N, L), 0.0);
            vec3 R = reflect(-L, N);
            float spec = pow(max(dot(V, R), 0.0), uMaterial.shininess);
            float distance = length(light.position - fragPos);
            // 经典的 常数/一次/二次 衰减公式：距离为 0 时衰减值就是
            // 1/constant（通常取 1.0，即近处满亮度）；距离变大后
            // 二次项占主导，得到接近真实世界的平方反比衰减。
            float attenuation = 1.0 / (light.constant
                                       + light.linear * distance
                                       + light.quadratic * distance * distance);
            return (light.ambient * diffMap
                    + light.diffuse  * diff * diffMap
                    + light.specular * spec * specMap) * attenuation;
        }

        vec3 CalcSpotLight(SpotLight light, vec3 N, vec3 V, vec3 fragPos,
                           vec3 diffMap, vec3 specMap) {
            vec3 L = normalize(light.position - fragPos);
            float diff = max(dot(N, L), 0.0);
            vec3 R = reflect(-L, N);
            float spec = pow(max(dot(V, R), 0.0), uMaterial.shininess);

            // 光锥测试：cosTheta 是“聚光灯瞄准方向”与“指向当前片元的方向”
            // 夹角的余弦——1.0 表示正中心，片元偏离瞄准时逐渐降到 0（甚至为负）。
            // cutOff/outerCutOff 存的也是余弦（而不是角度），
            // 这样比较只需一次便宜的点积，不用逐片元算 acos()。
            float cosTheta = dot(L, normalize(-light.direction));
            float epsilon = light.cutOff - light.outerCutOff;
            // 强度从 1.0（内锥以内）平滑渐隐到 0.0（外锥以外），
            // 而不是生硬的开关式边缘——否则手电筒会有刺眼的锯齿边。
            float intensity = clamp((cosTheta - light.outerCutOff) / epsilon, 0.0, 1.0);

            float distance = length(light.position - fragPos);
            float attenuation = 1.0 / (light.constant
                                       + light.linear * distance
                                       + light.quadratic * distance * distance);

            return (light.ambient * diffMap
                    + light.diffuse  * diff  * intensity * diffMap
                    + light.specular * spec  * intensity * specMap) * attenuation;
        }

        void main() {
            vec3 N = normalize(vNormal);
            // V = 从表面指向相机/眼睛的方向——每个 Calc*Light() 里的
            // 高光 reflect() 计算都需要它。
            vec3 V = normalize(uViewPos - vFragPos);
            vec3 diffMap = vec3(texture(uMaterial.diffuse, vUV));
            vec3 specMap = vec3(texture(uMaterial.specular, vUV));

            // 光照是累加的：从全黑开始，让每个光源叠加上自己的贡献。
            // 这就是为什么亮光源多了场景会“曝白”——没有自动的亮度
            // 再平衡，每个光源都只是往上叠亮度。
            vec3 result = vec3(0.0);
            result += CalcDirLight(uDirLight, N, V, diffMap, specMap);
            for (int i = 0; i < NR_POINT_LIGHTS; ++i) {
                result += CalcPointLight(uPointLights[i], N, V, vFragPos, diffMap, specMap);
            }
            result += CalcSpotLight(uSpotLight, N, V, vFragPos, diffMap, specMap);

            FragColor = vec4(result, 1.0);
        }
    )";

        return gfx::buildShaderProgram(vsSrc, fsSrc, "L12");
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

        return gfx::buildShaderProgram(vsSrc, fsSrc, "L12");
}

/// 程序生成漫反射贴图：暖色棋盘格。
/// 不从磁盘加载图片，而是直接在 CPU 数组里生成像素数据
/// （简单的 4x4 棋盘格），然后像普通图片一样上传到 GPU。
/// 这样课程/示例就没有外部资源依赖。
GLuint makeDiffuseMap() {
    const int size = 256, cells = 4, cellSize = size / cells;
    std::vector<unsigned char> data(size * size * 3);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const int cx = x / cellSize, cy = y / cellSize;
            const int idx = (y * size + x) * 3;
            if ((cx + cy) % 2 == 0) {
                data[idx + 0] = 255; data[idx + 1] = 128; data[idx + 2] = 50;
            } else {
                data[idx + 0] = 200; data[idx + 1] = 200; data[idx + 2] = 200;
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
/// 高光贴图控制表面*哪里*发亮——白色像素（255）完全显示高光，
/// 黑色像素（0）完全压制高光。十字图案让棋盘上哪些区域是
/// “光滑金属”、哪些是“哑光塑料”一目了然。
GLuint makeSpecularMap() {
    const int size = 256;
    const int thick = size / 8;
    std::vector<unsigned char> data(size * size * 3);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const int idx = (y * size + x) * 3;
            const bool vert = std::abs(x - size / 2) < thick / 2;
            const bool horiz = std::abs(y - size / 2) < thick / 2;
            const unsigned char v = (vert || horiz) ? 255 : 0;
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
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glGenerateMipmap(GL_TEXTURE_2D);
    return tex;
}

}  // namespace

int main() {
    gfx::Window window({"L12 — Multiple Lights", 1280, 720});
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    gfx::Mesh cube(gfx::geometry::cube(1.0f), "cube");
    gfx::Mesh lamp(gfx::geometry::cube(0.2f), "lamp");

    const GLuint program     = buildProgram();
    const GLuint lampProgram = buildLampProgram();

    const GLuint diffuseTex  = makeDiffuseMap();
    const GLuint specularTex = makeSpecularMap();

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

    const std::array<glm::vec3, 4> pointLightPositions = {{
        { 0.7f,  0.2f,  2.0f},
        { 2.3f, -3.3f, -4.0f},
        {-4.0f,  2.0f, -12.0f},
        { 0.0f,  0.0f, -3.0f},
    }};
    const std::array<glm::vec3, 4> pointLightColors = {{
        {1.0f, 0.0f, 0.0f},  // 红
        {0.0f, 1.0f, 0.0f},  // 绿
        {0.0f, 0.0f, 1.0f},  // 蓝
        {1.0f, 1.0f, 0.0f},  // 黄
    }};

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

        glUseProgram(program);

        const GLint locModel       = glGetUniformLocation(program, "uModel");
        const GLint locView        = glGetUniformLocation(program, "uView");
        const GLint locProj        = glGetUniformLocation(program, "uProjection");
        const GLint locViewPos     = glGetUniformLocation(program, "uViewPos");
        const GLint locMatDiffuse  = glGetUniformLocation(program, "uMaterial.diffuse");
        const GLint locMatSpecular = glGetUniformLocation(program, "uMaterial.specular");
        const GLint locMatShininess= glGetUniformLocation(program, "uMaterial.shininess");

        glUniformMatrix4fv(locView, 1, GL_FALSE, glm::value_ptr(view));
        glUniformMatrix4fv(locProj, 1, GL_FALSE, glm::value_ptr(projection));
        glUniform3fv(locViewPos, 1, glm::value_ptr(camera.position()));

        // 绑定材质贴图。
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, diffuseTex);
        glUniform1i(locMatDiffuse, 0);

        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, specularTex);
        glUniform1i(locMatSpecular, 1);

        glUniform1f(locMatShininess, 64.0f);

        // --- 平行光 ------------------------------------------------------
        glUniform3f(glGetUniformLocation(program, "uDirLight.direction"),
                    -0.2f, -1.0f, -0.3f);
        glUniform3f(glGetUniformLocation(program, "uDirLight.ambient"),
                    0.05f, 0.05f, 0.05f);
        glUniform3f(glGetUniformLocation(program, "uDirLight.diffuse"),
                    0.4f, 0.4f, 0.4f);
        glUniform3f(glGetUniformLocation(program, "uDirLight.specular"),
                    0.5f, 0.5f, 0.5f);

        // --- 点光源（共 4 盏）---------------------------------------------
        // GLSL 的 uniform 数组（`uPointLights[4]`）在 C++ 侧要按
        // 元素名字逐个访问，例如 "uPointLights[0].position"——
        // 没办法一次调用上传整个结构体数组，所以这里用 snprintf
        // 把每个元素的 uniform 名字拼成字符串，逐灯逐字段设置。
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
        const GLint locLampModel = glGetUniformLocation(lampProgram, "uModel");
        const GLint locLampView  = glGetUniformLocation(lampProgram, "uView");
        const GLint locLampProj  = glGetUniformLocation(lampProgram, "uProjection");
        const GLint locLampColor = glGetUniformLocation(lampProgram, "uLightColor");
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
    glDeleteTextures(1, &diffuseTex);
    glDeleteTextures(1, &specularTex);
    glDeleteProgram(program);
    glDeleteProgram(lampProgram);
    return 0;
}
