// =============================================================================
// 第 15 课 — Model 与材质系统
// =============================================================================
//
// 学习目标：
//   * 走完一个模型的完整渲染路径：
//       Model（一组 Mesh + 一组 Material）→ 逐网格绑定材质 → 绘制。
//   * 理解 gfx::Material 的“贴图优先、标量兜底”策略：
//       - 立方体的 MTL 里有 map_Kd → albedo 贴图生效（棋盘格）
//       - 球体的 MTL 里只有 Kd 颜色 → 回退到 baseColor 纯色
//   * 亲手写 Model::draw() 的“展开版”：遍历 meshes() + materials()，
//     按网格设置材质 uniform、绑定贴图、发起绘制。
//   * 用一个方向光 Phong 着色器把两个模型放在同一场景里对比。
//
// Model::draw() 与本课手动循环的关系：
//   Model::draw() 是便利接口：它替你遍历网格、把存在的贴图绑到
//   固定单元（albedo→0, normal→1, metallic→2, roughness→3, ao→4,
//   emissive→5），但不设置任何“标量”uniform（baseColor 等）。
//   需要逐材质控制时（如本课），就自己写循环——读懂这个循环，
//   你就读懂了 Model::draw 的全部行为。
//
// 操作方式：
//   鼠标/滚轮  — 环绕视角 / 缩放
//   R          — 热重载着色器
//   ESC        — 退出
//
// 动手试试：
//   在 model_phong.frag 里把 uHasAlbedo 强制改成 false 再按 R，
//   立方体会立刻退化成纯白（Kd=1,1,1）——直观感受贴图的作用。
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

/// 与第 13/14 课相同的资源定位逻辑：逐级上探寻找 assets/。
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
    std::fprintf(stderr, "[L15] 找不到 assets 目录（当前目录: %s）\n",
                 fs::current_path().string().c_str());
    return "assets";
}

/// Model::draw() 的“展开版”：逐网格设置材质 uniform 后绘制。
/// 这是本课的核心——看清便利接口背后到底发生了什么。
void drawModelWithMaterials(const gfx::Model& model, const gfx::Shader& shader,
                            const glm::mat4& modelMat) {
    shader.setMat4("uModel", modelMat);
    const auto& meshes = model.meshes();
    const auto& materials = model.materials();
    for (size_t i = 0; i < meshes.size(); ++i) {
        if (i < materials.size()) {
            const gfx::Material& mat = materials[i];
            // 贴图优先：有 albedo 贴图就绑到单元 0 并告诉着色器用它；
            // 否则把材质的 Kd 颜色作为 baseColor 兜底。
            if (mat.albedo) {
                mat.albedo->bind(0);
                shader.setBool("uHasAlbedo", true);
            } else {
                shader.setBool("uHasAlbedo", false);
            }
            shader.setVec3("uBaseColor", mat.baseColor);
        }
        meshes[i]->draw();
    }
}

}  // namespace

int main() {
    gfx::Window window({"L15 — Model 与材质", 1280, 720});
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    const std::string assets = findAssetsRoot();

    // --- 两个对比模型：带贴图的立方体 + 纯色的球体 -------------------------
    gfx::Model cube(assets + "/models/cube/cube.obj");
    gfx::Model sphere(assets + "/models/sphere/sphere.obj");
    if (!cube.loaded() || !sphere.loaded()) {
        std::fprintf(stderr, "[L15] 模型加载失败，检查 assets 路径。\n");
        return 1;
    }
    std::printf("[L15] 立方体: %zu 网格（棋盘格贴图）; 球体: %zu 网格（纯色材质）\n",
                cube.meshes().size(), sphere.meshes().size());

    gfx::Shader shader(assets + "/shaders/model_phong.vert",
                      assets + "/shaders/model_phong.frag");
    if (!shader.valid()) return 1;

    // sampler 的纹理单元号只需在链接后设置一次（Model 绑贴图到单元 0）。
    shader.use();
    shader.setInt("uAlbedo", 0);

    // 固定的方向光参数（“太阳”）。
    shader.setVec3("uLightDir", glm::vec3(-0.3f, -1.0f, -0.4f));
    shader.setVec3("uLightColor", glm::vec3(1.0f));
    shader.setFloat("uShininess", 64.0f);

    gfx::Camera camera(glm::vec3(0.0f, 1.0f, 5.0f));
    camera.setMode(gfx::Camera::Mode::Orbit);
    camera.setTarget(glm::vec3(0.0f, 0.0f, 0.0f));
    camera.setOrbitDistance(5.0f);

    window.setKeyCallback([&](int key, int, int action, int) {
        if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS) {
            glfwSetWindowShouldClose(glfwGetCurrentContext(), GLFW_TRUE);
        }
        if (key == GLFW_KEY_R && action == GLFW_PRESS) {
            // 热重载后 sampler 单元号要重设（新 program 的 uniform 是全新的）。
            const bool ok = shader.tryHotReload();
            if (ok) {
                shader.use();
                shader.setInt("uAlbedo", 0);
                shader.setVec3("uLightDir", glm::vec3(-0.3f, -1.0f, -0.4f));
                shader.setVec3("uLightColor", glm::vec3(1.0f));
                shader.setFloat("uShininess", 64.0f);
            }
            std::printf("[L15] 热重载着色器: %s\n", ok ? "成功" : "失败");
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
        shader.setVec3("uViewPos", camera.position());

        const float t = static_cast<float>(glfwGetTime());

        // 左侧：贴图立方体（缓慢自转）。
        glm::mat4 m = glm::translate(glm::mat4(1.0f), glm::vec3(-1.2f, 0.0f, 0.0f));
        m = glm::rotate(m, t * 0.5f, glm::vec3(0.0f, 1.0f, 0.0f));
        drawModelWithMaterials(cube, shader, m);

        // 右侧：纯色球体（反向自转）。
        m = glm::translate(glm::mat4(1.0f), glm::vec3(1.2f, 0.0f, 0.0f));
        m = glm::rotate(m, -t * 0.5f, glm::vec3(0.0f, 1.0f, 0.0f));
        drawModelWithMaterials(sphere, shader, m);
    });

    window.run();
    return 0;
}
