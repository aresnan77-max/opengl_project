// =============================================================================
// 第 13 课 — Assimp 模型加载
// =============================================================================
//
// 学习目标：
//   * 理解为什么需要模型加载库：手写顶点只能应付立方体，
//     真实模型（数千到数百万三角形）来自建模工具，必须用库读入。
//   * 了解 Assimp 的角色：把 .obj/.fbx/.gltf 等几十种格式
//     统一读成一棵内存中的“场景图”（节点树 + 网格 + 材质）。
//   * 认识导入时的后处理标志（三角化、生成法线、翻转 UV、
//     计算切线空间、合并重复顶点）——见 common/Model.cpp。
//   * 用“法线可视化”着色器检查加载结果是否正确。
//
// 本课管线：
//   assets/models/sphere/sphere.obj  (约 3000 三角形)
//        │  Assimp 读取 + 后处理
//        ▼
//   gfx::Model ──> 若干 gfx::Mesh（VAO/VBO/EBO 已上传 GPU）
//        │
//        ▼
//   normal_view 着色器：颜色 = 法线方向（检查法线是否平滑正确）
//
// 操作方式：
//   鼠标       — 环绕旋转（相机为 Orbit 模式，始终看向模型中心）
//   滚轮       — 拉近/拉远
//   R          — 热重载着色器（可边运行边改 assets/shaders/*.glsl）
//   ESC        — 退出
//
// 动手试试：
//   用文本编辑器打开 assets/models/sphere/sphere.obj，对照
//   v/vt/vn/f 四种行理解 OBJ 文本格式；再把 13 课的加载路径改成
//   cube/cube.obj，看法线可视化下立方体棱边处的颜色突变
//   （逐面法线 vs 球的平滑法线）。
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

/// 从当前工作目录逐级向上寻找 "assets" 目录。
/// 可执行文件在 cmake-build-debug/lessons/ 下，直接从 IDE 运行时
/// 工作目录可能是工程根或构建目录——逐级上探可以通吃这些情况。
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
    std::fprintf(stderr, "[L13] 找不到 assets 目录（当前目录: %s）\n",
                 fs::current_path().string().c_str());
    return "assets";  // 兜底：让后续加载报错而不是崩溃
}

}  // namespace

int main() {
    gfx::Window window({"L13 — Assimp 模型加载", 1280, 720});
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    const std::string assets = findAssetsRoot();

    // --- 用 gfx::Model 加载模型（内部走 Assimp，见 common/Model.cpp）--------
    gfx::Model model(assets + "/models/sphere/sphere.obj");
    if (!model.loaded()) {
        std::fprintf(stderr, "[L13] 模型加载失败，检查 assets 路径。\n");
        return 1;
    }
    std::printf("[L13] 加载完成: %zu 个网格, %zu 个材质\n",
                model.meshes().size(), model.materials().size());
    for (size_t i = 0; i < model.meshes().size(); ++i) {
        std::printf("  网格 %zu: %d 顶点, %d 索引\n", i,
                    model.meshes()[i]->vertexCount(),
                    model.meshes()[i]->indexCount());
    }

    // --- 法线可视化着色器（独立 .glsl 文件，支持热重载）--------------------
    gfx::Shader shader(assets + "/shaders/normal_view.vert",
                      assets + "/shaders/normal_view.frag");
    if (!shader.valid()) return 1;

    // --- 环绕相机：目标为模型中心（原点），初始距离 3 ---------------------
    gfx::Camera camera(glm::vec3(0.0f, 0.0f, 3.0f));
    camera.setMode(gfx::Camera::Mode::Orbit);
    camera.setTarget(glm::vec3(0.0f));
    camera.setOrbitDistance(3.0f);

    window.setKeyCallback([&](int key, int, int action, int) {
        if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS) {
            glfwSetWindowShouldClose(glfwGetCurrentContext(), GLFW_TRUE);
        }
        // 按 R 热重载着色器：改完 .glsl 文件不用重启程序就能看到效果。
        if (key == GLFW_KEY_R && action == GLFW_PRESS) {
            std::printf("[L13] 热重载着色器: %s\n",
                        shader.tryHotReload() ? "成功" : "失败（见上方日志）");
        }
    });

    // Orbit 相机：鼠标位移 → 绕目标旋转；滚轮 → 距离。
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

        // 模型缓慢自转，便于从各角度检查法线。
        glm::mat4 modelMat = glm::rotate(glm::mat4(1.0f),
                                         static_cast<float>(glfwGetTime()) * 0.3f,
                                         glm::vec3(0.0f, 1.0f, 0.0f));
        shader.setMat4("uModel", modelMat);

        // Model::draw 遍历所有网格并绑定各自贴图后逐个绘制。
        model.draw(shader);
    });

    window.run();
    return 0;
}
