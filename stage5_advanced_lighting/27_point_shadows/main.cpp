// =============================================================================
// 第 27 课 — 点光源阴影（Point Shadows）：全向深度立方体贴图
// =============================================================================
//
// 学习目标：
//   * 理解为什么点光源需要 6 个方向的深度图，以及立方体贴图为什么是天然容器。
//   * 掌握「存线性距离」而不是「存硬件深度」的做法及其代价。
//   * 亲手对比两条实现路线：逐面渲染 6 趟 vs 几何着色器一趟分层渲染。
//   * 理解 samplerCube 用方向向量采样的含义。
//   * 掌握全向阴影的 PCF：为什么用固定采样盘而不是规则网格。
//
// -----------------------------------------------------------------------------
// 从定向光到点光源：变了什么
// -----------------------------------------------------------------------------
//   L26 定向光            L27 点光源
//   ------------------    ---------------------------
//   一张 2D 深度图        立方体贴图（6 个面）
//   正交投影              透视投影，FOV = 90°（六个面正好拼满全景）
//   1 个光空间矩阵        6 个（每面一个 view）
//   传 lightSpacePos      只需方向 fragPos - lightPos
//   比较非线性深度        比较**线性距离**（自己写 gl_FragDepth）
//   1 次绘制场景          6 次，或 GS 分层一次搞定
//
// 为什么 FOV 必须是 90°：
//   立方体的一个面从中心看过去的张角正好是 90°×90°。
//   小于 90° 六个面之间会有缝（漏光），大于 90° 会重复覆盖（浪费精度）。
//   aspect 也必须是 1.0，因为面是正方形。
//
// -----------------------------------------------------------------------------
// 两条实现路线（按 3 切换）
// -----------------------------------------------------------------------------
//   A. 逐面 6 趟：循环 6 次，每次用 glFramebufferTexture2D 把
//      GL_TEXTURE_CUBE_MAP_POSITIVE_X + i 挂成深度附件，画一遍场景。
//      直观、可做逐面剔除，但 6 倍的 draw call 与状态切换。
//   B. GS 分层一趟：用 glFramebufferTexture（**不带 2D**）把整个立方体
//      挂上去，几何着色器写 gl_Layer 决定图元落到哪一面，
//      一次绘制填满 6 面。省 CPU，但引入 GS 开销、失去逐面剔除。
//   两条路线的画面应当**完全一致** —— 这本身就是最好的验证方法。
//
// -----------------------------------------------------------------------------
// 常见陷阱
// -----------------------------------------------------------------------------
//   1. 6 个 view 的 up 向量写错 → 某些面上下颠倒，阴影在特定方向诡异错位。
//      OpenGL 立方体贴图的约定有历史包袱（+Y/-Y 面的 up 是 ±Z），
//      本课直接照抄规范里的这组值，不要凭直觉推。
//   2. 主 pass 的 uFarPlane 和深度 pass 不一致 → 阴影整体偏移或消失。
//   3. 房间内壁忘了翻法线 → 整个房间是黑的（内壁全部背光）。
//   4. 立方体贴图用 GL_LINEAR + mipmap 却没生成 mipmap → 采样返回黑色。
//      深度立方体贴图不需要 mipmap，用 GL_LINEAR/GL_NEAREST 即可。
//   5. 分层渲染忘了用 glFramebufferTexture 而仍用 2D 版本 →
//      GS 写 gl_Layer 无效，只有第 0 面有内容。
//
// 操作方式：
//   1           — PCF 模式：无 / 20 方向采样盘 / 3x3x3 网格
//   2           — 调试视图：光照 / 阴影因子 / 立方体贴图里的距离
//   3           — 深度 pass 路线：GS 分层一趟 / 逐面 6 趟
//   4           — 光源移动动画开关
//   +/-         — 偏移量（bias）
//   WASD+空格/Shift+鼠标 — 移动视角（走到箱子背面看阴影的形状）
//   R           — 热重载着色器
//   ESC         — 退出
// =============================================================================

#include "Camera.h"
#include "Debug.h"
#include "Framebuffer.h"
#include "Geometry.h"
#include "Mesh.h"
#include "Shader.h"
#include "Texture.h"
#include "Window.h"

#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace {

constexpr int   kCubeSize  = 1024;
constexpr float kNearPlane = 1.0f;
constexpr float kFarPlane  = 25.0f;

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
    std::fprintf(stderr, "[L27] 找不到 assets 目录（当前目录: %s）\n",
                 fs::current_path().string().c_str());
    return "assets";
}

// 立方体贴图 6 个面的 view 矩阵。
// 顺序与 GL_TEXTURE_CUBE_MAP_POSITIVE_X + i 一致：+X, -X, +Y, -Y, +Z, -Z。
// up 向量这组值来自 OpenGL 规范对立方体贴图朝向的定义，
// 其中 ±Y 面的 up 是 ±Z —— 这不是随手写的，写错会让那两面上下颠倒。
std::array<glm::mat4, 6> buildShadowMatrices(const glm::vec3& lightPos) {
    // FOV 必须是 90°、aspect 必须是 1，才能让 6 个面正好无缝拼成全景。
    const glm::mat4 proj = glm::perspective(glm::radians(90.0f), 1.0f,
                                            kNearPlane, kFarPlane);
    return {
        proj * glm::lookAt(lightPos, lightPos + glm::vec3( 1, 0, 0), glm::vec3(0, -1,  0)),
        proj * glm::lookAt(lightPos, lightPos + glm::vec3(-1, 0, 0), glm::vec3(0, -1,  0)),
        proj * glm::lookAt(lightPos, lightPos + glm::vec3( 0, 1, 0), glm::vec3(0,  0,  1)),
        proj * glm::lookAt(lightPos, lightPos + glm::vec3( 0,-1, 0), glm::vec3(0,  0, -1)),
        proj * glm::lookAt(lightPos, lightPos + glm::vec3( 0, 0, 1), glm::vec3(0, -1,  0)),
        proj * glm::lookAt(lightPos, lightPos + glm::vec3( 0, 0,-1), glm::vec3(0, -1,  0)),
    };
}

const char* pcfName(int m) {
    switch (m) {
        case 1:  return "20 方向采样盘（半径随观察距离自适应，主流做法）";
        case 2:  return "3x3x3 网格（27 次采样，瑕疵呈网格状）";
        default: return "关闭（硬阴影，边缘锯齿明显）";
    }
}

const char* debugName(int d) {
    switch (d) {
        case 1:  return "阴影因子（白=全阴影）";
        case 2:  return "立方体贴图里的归一化距离";
        default: return "光照结果";
    }
}

struct SceneObject {
    glm::mat4 model;
    bool      reverseNormals;   // 房间内壁需要
    bool      useTexture;
    glm::vec3 color;
    float     uvScale;
    const gfx::Mesh* mesh;
};

}  // namespace

int main() {
    gfx::Window window({"L27 — 点光源阴影（深度立方体贴图）", 1280, 720});
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    const std::string assets = findAssetsRoot();

    // 路线 B：VS → GS（分层）→ FS
    gfx::Shader depthGS(assets + "/shaders/point_depth_gs.vert",
                       assets + "/shaders/point_depth.frag",
                       assets + "/shaders/point_depth.geom");
    // 路线 A：VS → FS，CPU 侧循环 6 次
    gfx::Shader depthPerFace(assets + "/shaders/point_depth.vert",
                            assets + "/shaders/point_depth.frag");
    gfx::Shader sceneShader(assets + "/shaders/point_shadow.vert",
                           assets + "/shaders/point_shadow.frag");
    if (!depthGS.valid() || !depthPerFace.valid() || !sceneShader.valid()) {
        return 1;
    }

    // --- 深度立方体贴图 -----------------------------------------------------
    gfx::TexturePtr depthCube = gfx::Texture::createEmptyCubemap(
        kCubeSize, GL_DEPTH_COMPONENT24, GL_DEPTH_COMPONENT, GL_FLOAT);
    if (!depthCube) return 1;
    {
        // 深度立方体贴图不需要 mipmap；如果 MIN_FILTER 设成 mipmap 模式
        // 却没生成 mipmap，采样会直接返回黑色（= 距离 0 = 处处有遮挡），
        // 表现为整个场景漆黑，是个非常常见的翻车点。
        depthCube->bind(0);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }

    gfx::Framebuffer depthFBO(kCubeSize, kCubeSize);
    depthFBO.bind();
    // 先按「整层挂载」检查一次完整性（分层渲染路线用的就是这种挂法）。
    // 注意是 glFramebufferTexture，**没有 2D** —— 带 2D 的版本只挂单面，
    // GS 写 gl_Layer 就无效了。
    glFramebufferTexture(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, depthCube->id(), 0);
    // 深度-only FBO 必须显式声明不写/不读颜色，否则
    // GL_FRAMEBUFFER_INCOMPLETE_DRAW_BUFFER。
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    if (!depthFBO.checkComplete("L27.depth_cube_fbo")) return 1;
    depthFBO.unbind();

    gfx::TexturePtr checker =
        gfx::Texture::loadFromFile(assets + "/models/cube/checker.png", true);

    gfx::Mesh room(gfx::geometry::cube(1.0f), "L27.room");
    gfx::Mesh box(gfx::geometry::cube(1.0f), "L27.box");
    gfx::Mesh ball(gfx::geometry::sphere(0.45f, 48, 24), "L27.ball");
    gfx::Mesh lamp(gfx::geometry::sphere(0.08f, 16, 8), "L27.lamp");

    gfx::Shader lampShader(assets + "/shaders/flat.vert",
                          assets + "/shaders/flat.frag");
    if (!lampShader.valid()) return 1;

    gfx::Camera camera(glm::vec3(0.0f, 0.0f, 5.0f), glm::vec3(0.0f, 1.0f, 0.0f),
                      -90.0f, 0.0f);
    camera.setMovementSpeed(3.0f);

    int   pcfMode   = 1;      // 1
    int   debugView = 0;      // 2
    bool  useLayered = true;  // 3
    bool  animate   = true;   // 4
    float bias      = 0.05f;  // +/-
    float lightT    = 0.0f;

    window.setKeyCallback([&](int key, int, int action, int) {
        if (action != GLFW_PRESS) return;
        if (key == GLFW_KEY_ESCAPE) glfwSetWindowShouldClose(window.handle(), GLFW_TRUE);
        if (key == GLFW_KEY_1) {
            pcfMode = (pcfMode + 1) % 3;
            std::printf("[L27] PCF: %s\n", pcfName(pcfMode));
        }
        if (key == GLFW_KEY_2) {
            debugView = (debugView + 1) % 3;
            std::printf("[L27] 调试视图: %s\n", debugName(debugView));
        }
        if (key == GLFW_KEY_3) {
            useLayered = !useLayered;
            std::printf("[L27] 深度 pass 路线: %s\n",
                        useLayered ? "GS 分层，一次绘制填满 6 面"
                                   : "逐面渲染，6 次绘制 + 6 次附件切换");
            std::printf("        两条路线的画面应当完全一致 —— "
                        "如果不一致，通常是 6 个 view 矩阵写错了。\n");
        }
        if (key == GLFW_KEY_4) {
            animate = !animate;
            std::printf("[L27] 光源移动: %s\n", animate ? "开" : "停");
        }
        if (key == GLFW_KEY_EQUAL || key == GLFW_KEY_KP_ADD) {
            bias = glm::min(bias + 0.01f, 0.5f);
            std::printf("[L27] bias = %.3f%s\n", bias,
                        bias > 0.2f ? "（过大：阴影开始脱离物体）" : "");
        }
        if (key == GLFW_KEY_MINUS || key == GLFW_KEY_KP_SUBTRACT) {
            bias = glm::max(bias - 0.01f, 0.0f);
            std::printf("[L27] bias = %.3f%s\n", bias,
                        bias < 0.02f ? "（过小：注意墙面上的条纹 acne）" : "");
        }
        if (key == GLFW_KEY_R) {
            const bool a = depthGS.tryHotReload();
            const bool b = depthPerFace.tryHotReload();
            const bool c = sceneShader.tryHotReload();
            std::printf("[L27] 热重载: depthGS=%s depthPerFace=%s scene=%s\n",
                        a ? "ok" : "-", b ? "ok" : "-", c ? "ok" : "-");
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
    window.setScrollCallback([&](double, double yo) {
        camera.processScroll(static_cast<float>(yo));
    });

    const glm::vec3 lightColor(1.0f, 0.96f, 0.88f);

    window.setFrameCallback([&](float dt) {
        gfx::Camera::Movement m = gfx::Camera::Movement::None;
        if (window.isKeyDown(GLFW_KEY_W)) m |= gfx::Camera::Movement::Forward;
        if (window.isKeyDown(GLFW_KEY_S)) m |= gfx::Camera::Movement::Back;
        if (window.isKeyDown(GLFW_KEY_A)) m |= gfx::Camera::Movement::Left;
        if (window.isKeyDown(GLFW_KEY_D)) m |= gfx::Camera::Movement::Right;
        if (window.isKeyDown(GLFW_KEY_SPACE))      m |= gfx::Camera::Movement::Up;
        if (window.isKeyDown(GLFW_KEY_LEFT_SHIFT)) m |= gfx::Camera::Movement::Down;
        camera.processKeyboard(m, dt);

        if (animate) lightT += dt * 0.6f;
        // 光源在房间中央小范围游走：影子的长度和方向随之变化，
        // 全向阴影的「全向」才体现得出来。
        const glm::vec3 lightPos(std::sin(lightT) * 1.6f,
                                 std::cos(lightT * 0.8f) * 0.9f,
                                 std::cos(lightT) * 1.2f);

        const std::array<glm::mat4, 6> shadowMatrices = buildShadowMatrices(lightPos);

        // --- 场景清单（两个 pass 共用） -------------------------------------
        const float t = static_cast<float>(glfwGetTime());
        std::vector<SceneObject> objects;
        // 房间：一个放大的立方体，相机在里面。法线必须翻转，
        // 否则内壁的法线朝外，全部背光 → 整个房间漆黑。
        objects.push_back({glm::scale(glm::mat4(1.0f), glm::vec3(10.0f)),
                           true, true, glm::vec3(1.0f), 4.0f, &room});
        {
            glm::mat4 mm = glm::translate(glm::mat4(1.0f), glm::vec3(3.0f, -2.6f, 0.0f));
            mm = glm::scale(mm, glm::vec3(1.4f));
            objects.push_back({mm, false, false,
                               glm::vec3(0.85f, 0.45f, 0.3f), 1.0f, &box});
        }
        {
            glm::mat4 mm = glm::translate(glm::mat4(1.0f), glm::vec3(-2.6f, 1.4f, 1.6f));
            mm = glm::rotate(mm, t * 0.5f, glm::normalize(glm::vec3(1, 0, 1)));
            objects.push_back({mm, false, false,
                               glm::vec3(0.4f, 0.7f, 0.85f), 1.0f, &box});
        }
        {
            glm::mat4 mm = glm::translate(glm::mat4(1.0f), glm::vec3(-1.2f, -2.4f, 2.4f));
            mm = glm::scale(mm, glm::vec3(0.7f));
            objects.push_back({mm, false, false,
                               glm::vec3(0.75f, 0.72f, 0.4f), 1.0f, &box});
        }
        {
            glm::mat4 mm = glm::translate(
                glm::mat4(1.0f),
                glm::vec3(1.6f, std::sin(t * 0.9f) * 0.8f, -2.2f));
            objects.push_back({mm, false, false,
                               glm::vec3(0.6f, 0.85f, 0.55f), 1.0f, &ball});
        }

        // =====================================================================
        // Pass 1：深度 —— 填满立方体贴图的 6 个面
        // =====================================================================
        gfx::pushDebugGroup("L27.depth_pass");
        depthFBO.bind();      // 顺带把视口设成 1024x1024
        // 房间是从内部看的，深度 pass 里不能剔除背面，
        // 否则墙壁不会被记录，阴影会穿墙。
        glDisable(GL_CULL_FACE);
        glEnable(GL_DEPTH_TEST);

        if (useLayered) {
            // 路线 B：整层挂载 + GS 写 gl_Layer，一次画完 6 面。
            glFramebufferTexture(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                                 depthCube->id(), 0);
            glClear(GL_DEPTH_BUFFER_BIT);   // 一次清掉全部 6 层

            depthGS.use();
            for (int i = 0; i < 6; ++i) {
                // uniform 数组元素可以按 "name[i]" 逐个设置。
                depthGS.setMat4("uShadowMatrices[" + std::to_string(i) + "]",
                                shadowMatrices[i]);
            }
            depthGS.setVec3("uLightPos", lightPos);
            depthGS.setFloat("uFarPlane", kFarPlane);
            for (const auto& o : objects) {
                depthGS.setMat4("uModel", o.model);
                o.mesh->draw();
            }
        } else {
            // 路线 A：逐面挂载 + 逐面绘制。
            depthPerFace.use();
            depthPerFace.setVec3("uLightPos", lightPos);
            depthPerFace.setFloat("uFarPlane", kFarPlane);
            for (int face = 0; face < 6; ++face) {
                depthFBO.attachDepthCubemap(depthCube, face);
                // 每挂上一面都要单独清 —— 这一面的深度缓冲是独立的。
                glClear(GL_DEPTH_BUFFER_BIT);
                depthPerFace.setMat4("uShadowMatrix", shadowMatrices[face]);
                for (const auto& o : objects) {
                    depthPerFace.setMat4("uModel", o.model);
                    o.mesh->draw();
                }
            }
        }
        depthFBO.unbind();
        gfx::popDebugGroup();

        // =====================================================================
        // Pass 2：着色
        // =====================================================================
        glViewport(0, 0, window.width(), window.height());
        glClearColor(0.02f, 0.02f, 0.03f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);   // 相机在房间内部，需要看到"背面"

        gfx::pushDebugGroup("L27.scene_pass");
        sceneShader.use();
        sceneShader.setMat4("uView", camera.viewMatrix());
        sceneShader.setMat4("uProjection", camera.projectionMatrix(window.aspect()));
        sceneShader.setVec3("uLightPos", lightPos);
        sceneShader.setVec3("uLightColor", lightColor);
        sceneShader.setVec3("uViewPos", camera.position());
        sceneShader.setFloat("uFarPlane", kFarPlane);
        sceneShader.setInt("uPCFMode", pcfMode);
        sceneShader.setFloat("uBias", bias);
        sceneShader.setInt("uDebugView", debugView);
        sceneShader.setInt("uDepthCube", 0);
        sceneShader.setInt("uDiffuseMap", 1);
        depthCube->bind(0);
        if (checker) checker->bind(1);

        for (const auto& o : objects) {
            sceneShader.setMat4("uModel", o.model);
            sceneShader.setBool("uReverseNormals", o.reverseNormals);
            sceneShader.setBool("uUseTexture", o.useTexture && checker != nullptr);
            sceneShader.setVec3("uObjectColor", o.color);
            sceneShader.setFloat("uUVScale", o.uvScale);
            o.mesh->draw();
        }
        gfx::popDebugGroup();

        // 光源小球：影子都是从这里发出去的，标出来才好判断方向对不对。
        {
            lampShader.use();
            lampShader.setMat4("uView", camera.viewMatrix());
            lampShader.setMat4("uProjection", camera.projectionMatrix(window.aspect()));
            lampShader.setMat4("uModel", glm::translate(glm::mat4(1.0f), lightPos));
            lampShader.setVec3("uColor", lightColor);
            lamp.draw();
        }
    });

    std::printf("[L27] PCF: %s | 路线: %s | bias = %.3f\n",
                pcfName(pcfMode),
                useLayered ? "GS 分层一趟" : "逐面 6 趟", bias);
    std::printf("[L27] 关键实验：\n");
    std::printf("      · 按 3 在两条实现路线间切换：画面应当完全一致，"
                "这是验证 6 个 view 矩阵正确性的最好办法。\n");
    std::printf("      · 按 2 切到「立方体贴图距离」视图，"
                "环视四周确认 6 个面都被填满了（漆黑的方向说明某面没画上）。\n");
    std::printf("      · 用 - 把 bias 调到 0，墙面上会出现条纹 acne；"
                "调到 0.3 以上阴影会脱离物体。\n");
    std::printf("      · 按 1 循环 PCF：注意 20 方向采样盘的柔化"
                "在远处会自动变宽，而 3x3x3 网格不会。\n");

    window.run();
    return 0;
}
