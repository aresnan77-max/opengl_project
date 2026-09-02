// =============================================================================
// 第 37 课 — 无绑定纹理（Bindless Textures）：让纹理脱离纹理单元
// =============================================================================
//
// 学习目标：
//   * 理解「纹理单元」为什么是批处理的天敌，以及无绑定纹理如何绕开它。
//   * 掌握三步用法：取句柄（glGetTextureHandleARB）→ 驻留
//     （glMakeTextureHandleResidentARB）→ 在着色器里构造 sampler。
//   * 掌握把 64 位句柄存进 SSBO、由 gl_InstanceID 索引的做法，从而
//     **一次实例化绘制画完几十种不同材质的物体**。
//   * 学会正确处理「扩展不可用」：GL_ARB_bindless_texture 不是核心特性，
//     必须运行时检测并优雅回退，而不是假定它存在。
//
// 传统路径的瓶颈在哪里：
//   sampler2D uniform 存的是**纹理单元号**，而纹理单元是全局状态槽
//   （GL_MAX_TEXTURE_IMAGE_UNITS 典型 32 个）。要画 N 种材质，就得
//   glBindTexture N 次，而绑定属于状态改变——状态一改就必须切批次。
//   于是「材质种类数」直接成了 draw call 数的下限。
//   L36 解决了「变换数据的批处理」，但只要材质还要绑定，批次照样被切碎。
//
// 无绑定纹理做了什么：
//   纹理由一个 GLuint64 句柄唯一标识，句柄就是普通数据，可以放进
//   SSBO/UBO 甚至顶点属性。着色器里用 sampler2D(uvec2) 就地构造采样器，
//   全程不碰任何纹理单元。CPU 在绘制循环里一次绑定都不需要。
//
// 常见陷阱：
//   * **句柄一旦创建，该纹理的采样器状态就被永久冻结**。之后再调
//     glTexParameteri 改过滤/环绕方式对这个句柄无效（甚至是未定义行为）。
//     所以务必「先配置完纹理（含 mipmap），再取句柄」。
//   * **句柄必须驻留（resident）才能采样**。用了非驻留句柄不会报 GL 错误，
//     而是直接崩驱动或读到垃圾——这是最难排查的一类问题。
//   * 句柄不是纹理名（GLuint id），两者绝不能混用。
//   * 驻留会占用资源，不是可以无限膨胀的；超大材质库需要自己管理驻留集合。
//   * GLSL 里必须写 #extension GL_ARB_bindless_texture : require，
//     因此**扩展检测要发生在编译着色器之前**——不支持时连编译都过不去。
//
// 操作方式：
//   1           — 传统路径（每个物体一次 glBindTexture + 一次 draw call）
//   2           — 无绑定纹理（一次实例化绘制，零绑定）
//   +/-         — 增减物体数量
//   鼠标 + WASD  — 移动视角，滚轮缩放
//   R           — 热重载着色器
//   ESC         — 退出
// =============================================================================

#include "Camera.h"
#include "Debug.h"
#include "Geometry.h"
#include "Mesh.h"
#include "Shader.h"
#include "Texture.h"
#include "Window.h"

#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

namespace {

constexpr int kMaxObjects = 8192;

/// 每个物体的实例数据，由 gl_InstanceID 索引。
/// texIndex 只用 .x，其余三个分量纯粹为了让结构体在 std430 下是 80 字节
/// （mat4 = 64 + uvec4 = 16）——uvec4 的对齐要求是 16 字节，用 uint 会
/// 被填充成同样大小，直接写成 uvec4 更不容易看错。
struct ObjectData {
    glm::mat4  model;
    glm::uvec4 texIndex;
};
static_assert(sizeof(ObjectData) == 80, "ObjectData 布局需与 GLSL std430 一致");

std::string findAssetsRoot() {
    namespace fs = std::filesystem;
    fs::path dir = fs::current_path();
    for (int i = 0; i < 6; ++i) {
        const fs::path candidate = dir / "assets";
        if (fs::exists(candidate) && fs::is_directory(candidate)) return candidate.string();
        if (!dir.has_parent_path()) break;
        dir = dir.parent_path();
    }
    std::fprintf(stderr, "[L37] 找不到 assets 目录\n");
    return "assets";
}

}  // namespace

int main() {
    gfx::Window window({"L37 — 无绑定纹理", 1280, 720});
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    const std::string assets = findAssetsRoot();
    const std::string sh = assets + "/shaders/";

    // =========================================================================
    // 第 0 步：扩展检测（必须在编译着色器之前）
    // =========================================================================
    // glad 在 gladLoadGL 时已经把所有扩展的可用性填进了 GLAD_GL_xxx 变量，
    // 直接读它即可，不用自己遍历 GL_EXTENSIONS 字符串。
    //
    // GL_ARB_bindless_texture 至今仍是扩展（NVIDIA 支持良好，AMD 部分支持，
    // Intel 桌面驱动基本不暴露），所以这一课**必须**准备好回退路径。
    const bool hasBindless = GLAD_GL_ARB_bindless_texture != 0;
    std::printf("[L37] GL_ARB_bindless_texture: %s\n", hasBindless ? "支持" : "不支持");
    if (!hasBindless) {
        std::printf("[L37] 当前驱动不支持无绑定纹理，仅传统路径可用。\n");
        std::printf("[L37] 课程注释仍完整描述了无绑定纹理的用法，可对照 bindless.frag 阅读。\n");
    }

    GLint maxTextureUnits = 0;
    glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &maxTextureUnits);
    std::printf("[L37] 片元着色器可用纹理单元数: %d —— 传统路径的材质数上限就受它约束\n",
                maxTextureUnits);

    // =========================================================================
    // 着色器：两条路径共用顶点着色器，片元着色器各一份
    // =========================================================================
    gfx::Shader classic(sh + "bindless.vert", sh + "bindless_fallback.frag");
    if (!classic.valid()) return 1;

    gfx::Shader bindless;
    if (hasBindless) {
        bindless = gfx::Shader(sh + "bindless.vert", sh + "bindless.frag");
        if (!bindless.valid()) {
            std::fprintf(stderr, "[L37] 无绑定纹理着色器编译失败，退回传统路径\n");
        }
    }
    const bool bindlessReady = hasBindless && bindless.valid();

    // =========================================================================
    // 材质库：把项目里现有的贴图全部当作独立材质加载
    // =========================================================================
    // 数量刻意超过「一次能舒服绑定的纹理单元数」量级，好让两条路径的差别
    // 有实际意义：传统路径下每种材质至少切一次批次。
    const std::vector<std::string> texturePaths = {
        "textures/pbr/gold/gold_albedo.png",
        "textures/pbr/gold/gold_metallic.png",
        "textures/pbr/gold/gold_roughness.png",
        "textures/pbr/rusted_iron/rusted_albedo.png",
        "textures/pbr/rusted_iron/rusted_metallic.png",
        "textures/pbr/rusted_iron/rusted_roughness.png",
        "textures/texgen/height.png",
        "textures/texgen/normal.png",
        "textures/skybox/px.png",
        "textures/skybox/nx.png",
        "textures/skybox/py.png",
        "textures/skybox/ny.png",
        "textures/skybox/pz.png",
        "textures/skybox/nz.png",
        "models/cube/checker.png",
    };

    std::vector<gfx::TexturePtr> textures;
    for (const std::string& rel : texturePaths) {
        gfx::TexturePtr t = gfx::Texture::loadFromFile(assets + "/" + rel, /*srgb=*/true,
                                                     /*generateMipmaps=*/true);
        if (t) textures.push_back(std::move(t));
    }
    if (textures.empty()) {
        std::fprintf(stderr, "[L37] 一张材质都没加载成功\n");
        return 1;
    }
    const auto textureCount = static_cast<GLuint>(textures.size());
    std::printf("[L37] 已加载 %u 种材质\n", textureCount);

    // =========================================================================
    // 第 1 步 + 第 2 步：取句柄并驻留
    // =========================================================================
    // 顺序很关键：Texture::loadFromFile 已经配好了过滤方式并生成了 mipmap，
    // 现在才取句柄。反过来（先取句柄再改采样器状态）是无效的——句柄冻结了
    // 纹理的采样器状态。
    std::vector<GLuint64> handles;
    if (bindlessReady) {
        handles.reserve(textures.size());
        for (const auto& t : textures) {
            const GLuint64 h = glGetTextureHandleARB(t->id());
            // 驻留：告诉驱动「这个纹理接下来会被着色器直接寻址，别把它
            // 搬走或换出」。忘了这一步 → 采样时直接崩，且没有 GL 错误。
            glMakeTextureHandleResidentARB(h);
            handles.push_back(h);
        }
        std::printf("[L37] 句柄示例: tex[0].id=%u -> handle=0x%016llX\n",
                    textures[0]->id(),
                    static_cast<unsigned long long>(handles[0]));
        std::printf("[L37] 句柄是 64 位的纹理描述符地址，与纹理名(id)完全是两回事。\n");
    }

    GLuint handleSsbo = 0;
    if (bindlessReady) {
        glGenBuffers(1, &handleSsbo);
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, handleSsbo);
        // GLuint64 数组与 GLSL 端的 uvec2 数组逐字节对应：都是 8 字节步长。
        glBufferData(GL_SHADER_STORAGE_BUFFER,
                     static_cast<GLsizeiptr>(handles.size() * sizeof(GLuint64)),
                     handles.data(), GL_STATIC_DRAW);
        gfx::labelObject(GL_BUFFER, "L37.handleSSBO", handleSsbo);
    }

    // =========================================================================
    // 实例数据 SSBO（binding 0）
    // =========================================================================
    std::vector<ObjectData> objects(kMaxObjects);
    {
        std::mt19937 rng(2024037);
        std::uniform_real_distribution<float> pos(-1.0f, 1.0f);
        for (int i = 0; i < kMaxObjects; ++i) {
            const glm::vec3 p(pos(rng) * 26.0f, pos(rng) * 15.0f, pos(rng) * 26.0f);
            objects[static_cast<size_t>(i)].model = glm::translate(glm::mat4(1.0f), p);
            // 材质轮询分配：相邻实例材质**不同**，这正是传统路径最难受的
            // 分布——每画一个都要换纹理。真实引擎会按材质排序来缓解，
            // 而无绑定纹理让排序变得不再必要。
            objects[static_cast<size_t>(i)].texIndex =
                glm::uvec4(static_cast<GLuint>(i) % textureCount, 0u, 0u, 0u);
        }
    }

    GLuint objectSsbo = 0;
    glGenBuffers(1, &objectSsbo);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, objectSsbo);
    glBufferData(GL_SHADER_STORAGE_BUFFER,
                 static_cast<GLsizeiptr>(objects.size() * sizeof(ObjectData)),
                 objects.data(), GL_STATIC_DRAW);
    gfx::labelObject(GL_BUFFER, "L37.objectSSBO", objectSsbo);

    gfx::Mesh cube(gfx::geometry::cube(0.9f), "L37.cube");

    // =========================================================================
    // 相机与交互
    // =========================================================================
    gfx::Camera camera(glm::vec3(0.0f, 0.0f, 48.0f), glm::vec3(0.0f, 1.0f, 0.0f),
                      -90.0f, 0.0f);
    camera.setMovementSpeed(22.0f);

    int mode        = bindlessReady ? 1 : 0;
    int objectCount = 2048;

    window.setKeyCallback([&](int key, int, int action, int) {
        if (action != GLFW_PRESS) return;
        if (key == GLFW_KEY_ESCAPE) glfwSetWindowShouldClose(window.handle(), GLFW_TRUE);
        if (key == GLFW_KEY_1) {
            mode = 0;
            std::printf("[L37] 路径: 传统绑定 (%d 次 bind + %d 次 draw)\n",
                        objectCount, objectCount);
        }
        if (key == GLFW_KEY_2) {
            if (!bindlessReady) {
                std::printf("[L37] 当前驱动不支持无绑定纹理，无法切换。\n");
            } else {
                mode = 1;
                std::printf("[L37] 路径: 无绑定纹理 (0 次 bind + 1 次 draw)\n");
            }
        }
        if (key == GLFW_KEY_EQUAL || key == GLFW_KEY_KP_ADD) {
            objectCount = std::min(objectCount * 2, kMaxObjects);
            std::printf("[L37] 物体数: %d\n", objectCount);
        }
        if (key == GLFW_KEY_MINUS || key == GLFW_KEY_KP_SUBTRACT) {
            objectCount = std::max(objectCount / 2, 16);
            std::printf("[L37] 物体数: %d\n", objectCount);
        }
        if (key == GLFW_KEY_R) {
            classic.recompileFromDisk();
            if (bindlessReady) bindless.recompileFromDisk();
        }
    });

    double lastX = window.width() / 2.0, lastY = window.height() / 2.0;
    bool firstMouse = true;
    window.setMouseMoveCallback([&](double x, double y) {
        if (firstMouse) { lastX = x; lastY = y; firstMouse = false; return; }
        camera.processMouse(static_cast<float>(x - lastX), static_cast<float>(lastY - y));
        lastX = x; lastY = y;
    });
    window.setScrollCallback([&](double, double yo) {
        camera.processScroll(static_cast<float>(yo));
    });

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);

    double avgCpuMs = 0.0;
    int    frame    = 0;

    window.setFrameCallback([&](float dt) {
        gfx::Camera::Movement m = gfx::Camera::Movement::None;
        if (window.isKeyDown(GLFW_KEY_W)) m |= gfx::Camera::Movement::Forward;
        if (window.isKeyDown(GLFW_KEY_S)) m |= gfx::Camera::Movement::Back;
        if (window.isKeyDown(GLFW_KEY_A)) m |= gfx::Camera::Movement::Left;
        if (window.isKeyDown(GLFW_KEY_D)) m |= gfx::Camera::Movement::Right;
        camera.processKeyboard(m, dt);

        glViewport(0, 0, window.width(), window.height());
        glClearColor(0.05f, 0.06f, 0.08f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        gfx::Shader& shader = (mode == 1) ? bindless : classic;
        shader.use();
        shader.setMat4("uView", camera.viewMatrix());
        shader.setMat4("uProjection", camera.projectionMatrix(window.aspect()));
        shader.setVec3("uCamPos", camera.position());
        shader.setVec3("uLightDir", glm::normalize(glm::vec3(-0.4f, -1.0f, -0.35f)));

        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, objectSsbo);

        const auto t0 = std::chrono::high_resolution_clock::now();

        if (mode == 0) {
            // ============ 路径 1：传统绑定 ============
            // 每个物体：换纹理 → 传索引 → 一次 draw call。
            // 注意这里 bind 与 draw 是**成对**的，无法合并：纹理绑定是
            // 全局状态，一旦改变，之前提交的绘制必须先落定。
            gfx::pushDebugGroup("L37.classic_bind");
            shader.setBool("uUseInstancing", false);
            shader.setInt("uTexture", 0);
            for (int i = 0; i < objectCount; ++i) {
                textures[static_cast<size_t>(i) % textures.size()]->bind(0);
                shader.setInt("uObjectIndex", i);
                cube.draw();
            }
            gfx::popDebugGroup();
        } else {
            // ============ 路径 2：无绑定纹理 + 一次实例化绘制 ============
            // CPU 侧的绘制代码是**常数长度**的：不管画 16 个还是 8192 个，
            // 不管用了多少种材质，都只有下面这几行。
            gfx::pushDebugGroup("L37.bindless");
            shader.setBool("uUseInstancing", true);
            glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, handleSsbo);
            cube.drawInstanced(objectCount);
            gfx::popDebugGroup();
        }

        const auto t1 = std::chrono::high_resolution_clock::now();
        const double cpuMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
        avgCpuMs = (frame == 0) ? cpuMs : avgCpuMs * 0.95 + cpuMs * 0.05;

        if (++frame % 60 == 0) {
            char title[220];
            std::snprintf(title, sizeof(title),
                          "L37 — 无绑定纹理 | %s | %d 物体 / %u 种材质 | CPU 提交 %.3f ms | %.1f FPS",
                          mode == 1 ? "无绑定 (1 draw)" : "传统绑定 (N draw)",
                          objectCount, textureCount, avgCpuMs,
                          dt > 0.0f ? 1.0f / dt : 0.0f);
            glfwSetWindowTitle(window.handle(), title);
        }
    });

    std::printf("[L37] 两条路径画面完全相同，请对比标题栏里的「CPU 提交」耗时。\n");
    if (bindlessReady) {
        std::printf("[L37] 按 1/2 来回切换：无绑定路径的耗时几乎不随物体数变化。\n");
    }
    window.run();

    // =========================================================================
    // 清理：解除驻留
    // =========================================================================
    // 驻留是显式申请的资源，程序退出前应显式释放。删除纹理时驱动通常会
    // 自动处理，但依赖这一点不是好习惯——尤其在长时间运行、材质集合动态
    // 变化的场景里，驻留集合必须自己管。
    if (bindlessReady) {
        for (const GLuint64 h : handles) glMakeTextureHandleNonResidentARB(h);
        glDeleteBuffers(1, &handleSsbo);
    }
    glDeleteBuffers(1, &objectSsbo);
    return 0;
}
