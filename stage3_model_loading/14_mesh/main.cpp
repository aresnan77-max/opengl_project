// =============================================================================
// 第 14 课 — Mesh：网格类的内部结构
// =============================================================================
//
// 学习目标：
//   * 看清一个网格在 GPU 侧的三个对象如何协同：
//       VAO —— 记住“怎么读”顶点数据（属性布局）
//       VBO —— 顶点数据本身（位置/法线/UV/切线，交错存储）
//       EBO —— 索引列表，让共享顶点只存一份
//   * 理解交错顶点布局（interleaved layout）：
//       每个 Vertex 是 {pos, normal, uv, tangent, bitangent} 共 14 个 float，
//       glVertexAttribPointer 用 offsetof() 指出每个属性的字节偏移。
//       （实现见 common/Mesh.cpp，配合注释阅读。）
//   * 用 glPolygonMode 切换 填充/线框/点 三种光栅化模式，
//     直观检查网格的拓扑结构。
//   * 通过 meshes() 接口读取每个网格的顶点/索引统计信息。
//
// 为什么索引绘制（EBO）重要？
//   一个立方体只有 8 个角点，却有 12 个三角形共 36 个顶点引用。
//   没有 EBO 就得把角点重复存储；有了 EBO，VBO 只存唯一顶点，
//   EBO 里的索引告诉 GPU 每 3 个一组如何拼三角形。
//   顶点越多省得越多：本课的球体约 1500 顶点 / 9000 索引。
//
// 操作方式：
//   鼠标/滚轮  — 环绕视角 / 缩放
//   1          — 填充模式（GL_FILL，默认）
//   2          — 线框模式（GL_LINE）：看三角形剖分
//   3          — 点模式（GL_POINT）：看顶点密度分布
//   R          — 热重载着色器
//   ESC        — 退出
//
// 动手试试：
//   线框模式下拉近看球的南北极——注意 UV 球在极点处三角形
//   又小又密（“极点收缩”问题），这也是真实资产常用
//   二十面体球（icosphere）替代 UV 球的原因。
// =============================================================================

#include "Camera.h"
#include "Debug.h"
#include "Model.h"
#include "Shader.h"
#include "Window.h"

#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <cstdio>
#include <filesystem>
#include <string>

namespace {

/// 与第 13 课相同的资源定位逻辑：逐级上探寻找 assets/。
std::string findAssetsRoot() {
    namespace fs = std::filesystem;
    fs::path dir = fs::current_path();
    for (int i = 0; i < 6; ++i) {
        const fs::path candidate = dir / "assets";
        if (fs::exists(candidate) && fs::is_directory(candidate)) {
            return candidate.string();
        }
        if (!dir.has_parent_path()) break;
        dir = dir.parent_path();
    }
    std::fprintf(stderr, "[L14] 找不到 assets 目录（当前目录: %s）\n",
                 fs::current_path().string().c_str());
    return "assets";
}

}  // namespace

int main() {
    gfx::Window window({"L14 — Mesh 网格", 1280, 720});
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    const std::string assets = findAssetsRoot();

    // 加载球体模型，然后*越过* Model 的便利接口，直接观察 Mesh 层。
    gfx::Model model(assets + "/models/sphere/sphere.obj");
    if (!model.loaded()) {
        std::fprintf(stderr, "[L14] 模型加载失败。\n");
        return 1;
    }

    // --- 打印每个网格的统计信息：顶点数 / 索引数 / 三角形数 ----------------
    std::printf("[L14] 模型包含 %zu 个网格:\n", model.meshes().size());
    for (size_t i = 0; i < model.meshes().size(); ++i) {
        const auto& m = model.meshes()[i];
        std::printf("  网格 %zu: 顶点 %d, 索引 %d, 三角形 %d, VAO=%u\n",
                    i, m->vertexCount(), m->indexCount(),
                    m->indexCount() / 3, m->vao());
    }

    // 纯色着色器：整个网格一个颜色，重点看形状而不是光照。
    gfx::Shader shader(assets + "/shaders/flat.vert",
                      assets + "/shaders/flat.frag");
    if (!shader.valid()) return 1;

    gfx::Camera camera(glm::vec3(0.0f, 0.0f, 3.0f));
    camera.setMode(gfx::Camera::Mode::Orbit);
    camera.setTarget(glm::vec3(0.0f));
    camera.setOrbitDistance(3.0f);

    // --- 光栅化模式切换：1=填充 2=线框 3=点 --------------------------------
    window.setKeyCallback([&](int key, int, int action, int) {
        if (action != GLFW_PRESS) return;
        if (key == GLFW_KEY_ESCAPE) {
            glfwSetWindowShouldClose(glfwGetCurrentContext(), GLFW_TRUE);
        }
        if (key == GLFW_KEY_1) glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
        if (key == GLFW_KEY_2) glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
        if (key == GLFW_KEY_3) glPolygonMode(GL_FRONT_AND_BACK, GL_POINT);
        if (key == GLFW_KEY_R) {
            std::printf("[L14] 热重载着色器: %s\n",
                        shader.tryHotReload() ? "成功" : "失败");
        }
    });

    double lastX = window.width() / 2.0, lastY = window.height() / 2.0;
    bool firstMouse = true;
    window.setMouseMoveCallback([&](double x, double y) {
        if (firstMouse) { lastX = x; lastY = y; firstMouse = false; return; }
        camera.processMouse(static_cast<float>(x - lastX),
                            static_cast<float>(lastY - y));
        lastX = x; lastY = y;
    });
    window.setScrollCallback([&](double, double yoffset) {
        camera.processScroll(static_cast<float>(yoffset));
    });

    window.setFrameCallback([&](float) {
        shader.use();
        shader.setMat4("uView", camera.viewMatrix());
        shader.setMat4("uProjection", camera.projectionMatrix(window.aspect()));
        shader.setVec3("uColor", glm::vec3(0.4f, 0.8f, 1.0f));

        glm::mat4 modelMat = glm::rotate(glm::mat4(1.0f),
                                         static_cast<float>(glfwGetTime()) * 0.3f,
                                         glm::vec3(0.0f, 1.0f, 0.0f));
        shader.setMat4("uModel", modelMat);

        // 手动遍历网格逐个绘制——这正是 Model::draw() 内部做的事，
        // 这里摊开写，让你看清“模型 = 一组网格”这一事实。
        for (const auto& mesh : model.meshes()) {
            mesh->draw();
        }
    });

    window.run();
    return 0;
}
