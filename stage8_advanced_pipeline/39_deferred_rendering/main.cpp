// =============================================================================
// L39 — Deferred Rendering（延迟渲染）
// =============================================================================
//
// ## 学习目标
//   1. 用 MRT（多渲染目标）一遍绘制填满 G-Buffer：位置 / 法线 / 颜色+高光
//   2. 理解延迟渲染为什么能让「光源数量」几乎不受物体数量影响
//   3. 亲手对比前向与延迟：同样的场景、同样的光照公式、不同的 FPS 曲线
//   4. 掌握延迟管线的两个必备工程手法：G-Buffer 逐通道可视化、深度缓冲
//      拷贝（让延迟画完的画面还能继续前向叠加东西）
//
// ## 原理
// 前向渲染的着色开销是 O(片元 × 覆盖层数 × 光源数)。同一个像素被 K 个
// 物体先后覆盖，就算 K 遍光照，其中 K-1 遍最后被深度测试丢掉。
//
// 延迟渲染把它拆成两个 pass：
//   ① 几何 pass：正常光栅化整个场景，但**不算光照**，而是把每个像素
//      最终可见表面的属性写进几张全屏纹理（G-Buffer）。深度测试在这一步
//      就把「谁可见」定死了。
//   ② 光照 pass：画一个铺满屏幕的四边形，逐像素读回 G-Buffer 的属性，
//      遍历所有光源算一次光照。
// 于是着色开销变成 O(像素 × 光源数)——与场景里有多少物体、遮挡多严重
// 完全无关。这就是 2000 年代中期起 3A 游戏普遍转向延迟渲染的原因。
//
// ## 常见陷阱
//   1. **忘了 glDrawBuffers**：FBO 默认只写 COLOR_ATTACHMENT0，片元着色器
//      里 location 1/2 的输出被静默丢弃，法线图和颜色图全黑，且不报 GL
//      错误。本课依赖 gfx::Framebuffer::attachColor 自动维护这个声明。
//   2. **位置/法线用了 RGBA8**：只有 [0,1] 和 8 位精度，世界坐标一存就烂。
//      必须 RGBA16F 起步。
//   3. **背景像素没做标记**：几何 pass 没覆盖到的像素，G-Buffer 里是清屏值。
//      如果不区分，光照 pass 会把天空当成世界原点的一个表面来照亮。本课
//      靠位置图的 alpha 通道当「这里有几何」的标记（清屏 alpha=0，写入时 1）。
//   4. **光照 pass 开着深度测试**：全屏四边形的深度会被 G-Buffer 的深度
//      挡掉，屏幕一片漆黑。全屏 pass 必须 glDisable(GL_DEPTH_TEST)。
//   5. **窗口缩放后没重建 G-Buffer**：纹理还是旧尺寸，采样 UV 对不上，
//      画面被拉伸错位。本课在 resize 回调里整套重建。
//   6. **开着垂直同步测性能**：FPS 被锁在刷新率上，两条路径都是 60，什么
//      都对比不出来。本课特意关掉 vsync。
//
// ## 操作方式
//   1 / 2       切换前向 / 延迟渲染（画面应几乎一致，看标题栏的 FPS 差异）
//   3 4 5 6     可视化 G-Buffer：位置 / 法线 / 颜色 / 高光（仅延迟模式有效）
//   + / -       光源数量翻倍 / 减半
//   [ / ]       物体数量减半 / 翻倍
//   空格         暂停光源动画
//   L           显示/隐藏光源位置指示球
//   R           热重载着色器
//   WASD + 鼠标 移动视角，滚轮缩放
//   ESC         退出
// =============================================================================

#include "Camera.h"
#include "Debug.h"
#include "Framebuffer.h"
#include "Geometry.h"
#include "Mesh.h"
#include "Shader.h"
#include "Texture.h"
#include "Window.h"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <random>
#include <vector>

namespace {

constexpr int kMaxLights  = 1024;
constexpr int kMaxObjects = 2048;

// 光源数据，布局必须与 GLSL 里的 struct Light 一致。
// std430 下 vec4 各占 16 字节，紧密排列，无需填充。
struct Light {
    glm::vec4 posRadius;   // xyz = 位置, w = 影响半径
    glm::vec4 color;       // rgb = 颜色 × 强度
};
static_assert(sizeof(Light) == 32, "Light 布局需与 GLSL std430 一致");

// 场景里的一个物体。model 与 normalMatrix 都是静态的，开场算一次即可。
struct SceneObject {
    glm::mat4 model{1.0f};
    glm::mat3 normalMatrix{1.0f};
    glm::vec3 tint{1.0f};
    float     specular = 0.5f;
    int       meshIndex = 0;
};

// 衰减公式：att(d) = 1 / (1 + 0.09 d + 0.032 d²)，与两个片元着色器里一致。
constexpr float kAttLinear    = 0.09f;
constexpr float kAttQuadratic = 0.032f;

/// 由「亮度衰减到 5/256 以下」反解光源的影响半径。
///
/// 这是延迟渲染里计算光体积大小的标准做法：先定一个视觉上可以忽略的
/// 亮度阈值（8 位显示器上 5/256 已经看不出来了），再解二次方程求出
/// 光照衰减到该阈值的距离。半径给得太小会看到光斑被切掉的硬边，
/// 给得太大则白白让更多像素进入光源的影响范围。
float radiusForLight(const glm::vec3& color) {
    const float lightMax = std::max({color.r, color.g, color.b});
    const float threshold = 256.0f / 5.0f;   // 亮度阈值的倒数
    const float disc = kAttLinear * kAttLinear
                     - 4.0f * kAttQuadratic * (1.0f - lightMax * threshold);
    if (disc <= 0.0f) return 1.0f;
    return (-kAttLinear + std::sqrt(disc)) / (2.0f * kAttQuadratic);
}

const char* modeName(int mode) {
    switch (mode) {
        case 0:  return "前向渲染";
        case 1:  return "延迟渲染";
        case 2:  return "G-Buffer: 位置";
        case 3:  return "G-Buffer: 法线";
        case 4:  return "G-Buffer: 颜色";
        default: return "G-Buffer: 高光";
    }
}

/// G-Buffer 的三张纹理 + 一个 FBO 打包在一起，方便 resize 时整套重建。
struct GBuffer {
    std::unique_ptr<gfx::Framebuffer> fbo;
    gfx::TexturePtr position;    // RGBA16F：世界坐标 + 「有几何」标记
    gfx::TexturePtr normal;      // RGBA16F：世界法线
    gfx::TexturePtr albedoSpec;  // RGBA8  ：漫反射颜色 + 高光强度
    int width = 0;
    int height = 0;

    [[nodiscard]] double megabytes() const {
        const double px = static_cast<double>(width) * height;
        return px * (8 + 8 + 4) / (1024.0 * 1024.0);
    }
};

/// G-Buffer 纹理必须用 GL_NEAREST。Texture::createEmpty2D 默认给的是
/// GL_LINEAR（后处理场景需要），这里显式覆盖：位置和法线做线性插值
/// 得到的是没有物理意义的平均值，一旦将来改成半分辨率就会出错。
void forceNearest(const gfx::TexturePtr& tex) {
    glBindTexture(GL_TEXTURE_2D, tex->id());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, 0);
}

GBuffer createGBuffer(int width, int height) {
    GBuffer gb;
    gb.width  = width;
    gb.height = height;

    // 位置与法线用半精度浮点。RGB16F 也够用，但 RGBA16F 对齐更友好，
    // 而且这里正好需要 alpha 通道当「有几何」的标记位。
    gb.position   = gfx::Texture::createEmpty2D(width, height, GL_RGBA16F, GL_RGBA, GL_FLOAT);
    gb.normal     = gfx::Texture::createEmpty2D(width, height, GL_RGBA16F, GL_RGBA, GL_FLOAT);
    // 颜色是 [0,1] 的低动态范围数据，RGBA8 足够，省一半带宽。
    gb.albedoSpec = gfx::Texture::createEmpty2D(width, height, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE);

    forceNearest(gb.position);
    forceNearest(gb.normal);
    forceNearest(gb.albedoSpec);

    gb.fbo = std::make_unique<gfx::Framebuffer>(width, height);
    gb.fbo->bind();
    // 挂接顺序 = 颜色附件顺序 = 片元着色器里 location 的顺序，三者必须对齐。
    gb.fbo->attachColor(gb.position);
    gb.fbo->attachColor(gb.normal);
    gb.fbo->attachColor(gb.albedoSpec);
    // 几何 pass 需要正常的深度测试来决定每个像素的可见表面。
    gb.fbo->attachDepthStencil();
    gb.fbo->unbind();

    gb.fbo->checkComplete("L39.gbuffer");
    std::printf("[L39] G-Buffer 重建为 %d×%d，颜色附件 %d 个，约 %.1f MB/帧\n",
                width, height, gb.fbo->colorAttachmentCount(), gb.megabytes());
    return gb;
}

}  // namespace

int main() {
    gfx::Window::Config cfg;
    cfg.title  = "L39 — Deferred Rendering";
    cfg.width  = 1280;
    cfg.height = 720;
    // 关掉垂直同步：本课要靠 FPS 对比两条渲染路径的开销，开着 vsync
    // 会把两边都锁在刷新率上，什么差异都看不出来。
    cfg.vsync  = false;
    gfx::Window window(cfg);

    gfx::enableDebugOutput();

    GLint maxAttachments = 0, maxDrawBuffers = 0;
    glGetIntegerv(GL_MAX_COLOR_ATTACHMENTS, &maxAttachments);
    glGetIntegerv(GL_MAX_DRAW_BUFFERS, &maxDrawBuffers);
    std::printf("[L39] GL_MAX_COLOR_ATTACHMENTS = %d, GL_MAX_DRAW_BUFFERS = %d\n",
                maxAttachments, maxDrawBuffers);

    // =========================================================================
    // 着色器：几何 pass / 光照 pass / 前向对照 / G-Buffer 可视化
    // =========================================================================
    const std::string sh = "assets/shaders/";
    gfx::Shader geometryPass(sh + "gbuffer.vert", sh + "gbuffer.frag");
    gfx::Shader lightingPass(sh + "post.vert",   sh + "deferred_lighting.frag");
    gfx::Shader forwardPass(sh + "gbuffer.vert", sh + "forward_lights.frag");
    gfx::Shader debugPass(sh + "post.vert",      sh + "gbuffer_debug.frag");
    gfx::Shader lightMarker(sh + "flat.vert",    sh + "flat.frag");
    if (!geometryPass.valid() || !lightingPass.valid() || !forwardPass.valid()
        || !debugPass.valid() || !lightMarker.valid()) {
        std::fprintf(stderr, "[L39] 着色器编译失败。\n");
        return 1;
    }

    // =========================================================================
    // 网格与贴图
    // =========================================================================
    gfx::Mesh cube(gfx::geometry::cube(1.0f), "L39.cube");
    gfx::Mesh sphere(gfx::geometry::sphere(0.5f, 24, 12), "L39.sphere");
    gfx::Mesh torus(gfx::geometry::torus(0.35f, 0.15f, 24, 12), "L39.torus");
    gfx::Mesh ground(gfx::geometry::plane(1.0f, 1.0f, 1, 1), "L39.ground");
    gfx::Mesh fullscreen(gfx::geometry::quad(2.0f), "L39.fullscreenQuad");
    gfx::Mesh marker(gfx::geometry::sphere(0.5f, 8, 6), "L39.lightMarker");

    const gfx::Mesh* meshes[3] = {&cube, &sphere, &torus};

    gfx::TexturePtr albedoTex =
        gfx::Texture::loadFromFile("assets/models/cube/checker.png", true, true);
    if (!albedoTex) {
        std::fprintf(stderr, "[L39] 贴图加载失败。\n");
        return 1;
    }

    // =========================================================================
    // 场景：一片网格排布的物体 + 一块地板
    // =========================================================================
    constexpr float kFieldHalf = 22.0f;   // 场景水平半径

    std::vector<SceneObject> objects;
    objects.reserve(kMaxObjects);
    {
        std::mt19937 rng(20260814);
        std::uniform_real_distribution<float> unit(0.0f, 1.0f);
        std::uniform_real_distribution<float> signed01(-1.0f, 1.0f);

        for (int i = 0; i < kMaxObjects; ++i) {
            SceneObject o;
            const glm::vec3 pos(signed01(rng) * kFieldHalf,
                                unit(rng) * 5.0f + 0.5f,
                                signed01(rng) * kFieldHalf);
            const float scale = 0.6f + unit(rng) * 1.1f;

            o.model = glm::translate(glm::mat4(1.0f), pos);
            o.model = glm::rotate(o.model, unit(rng) * 6.2832f,
                                  glm::normalize(glm::vec3(signed01(rng),
                                                           signed01(rng) + 0.1f,
                                                           signed01(rng))));
            // 刻意用非等比缩放：这样一旦法线矩阵传错，法线图上立刻能看出来。
            o.model = glm::scale(o.model, glm::vec3(scale, scale * 0.8f, scale));

            // 法线矩阵：非等比缩放下必须用逆转置，直接用 mat3(model) 会让
            // 法线偏离表面，表现为光照方向诡异。
            o.normalMatrix = glm::transpose(glm::inverse(glm::mat3(o.model)));

            const float h = unit(rng);
            o.tint = glm::vec3(0.55f + 0.45f * std::cos(6.2832f * h),
                               0.55f + 0.45f * std::cos(6.2832f * (h + 0.33f)),
                               0.55f + 0.45f * std::cos(6.2832f * (h + 0.67f)));
            o.specular  = 0.2f + unit(rng) * 0.8f;
            o.meshIndex = i % 3;
            objects.push_back(o);
        }
    }

    // 地板单独处理：它非常大，是制造 overdraw 的主力，也让光斑看得清楚。
    SceneObject floorObj;
    floorObj.model = glm::scale(glm::mat4(1.0f),
                                glm::vec3(kFieldHalf * 2.6f, 1.0f, kFieldHalf * 2.6f));
    floorObj.normalMatrix = glm::transpose(glm::inverse(glm::mat3(floorObj.model)));
    floorObj.tint     = glm::vec3(0.75f);
    floorObj.specular = 0.15f;

    // =========================================================================
    // 光源：位置随机，半径由亮度反解
    // =========================================================================
    std::vector<Light> lights(kMaxLights);
    std::vector<glm::vec3> lightBasePos(kMaxLights);
    std::vector<float> lightPhase(kMaxLights);
    {
        std::mt19937 rng(4242);
        std::uniform_real_distribution<float> unit(0.0f, 1.0f);
        std::uniform_real_distribution<float> signed01(-1.0f, 1.0f);

        for (int i = 0; i < kMaxLights; ++i) {
            const glm::vec3 pos(signed01(rng) * kFieldHalf,
                                0.8f + unit(rng) * 5.0f,
                                signed01(rng) * kFieldHalf);
            const float h = unit(rng);
            const glm::vec3 color(0.35f + 0.65f * unit(rng) * (0.5f + 0.5f * std::cos(6.2832f * h)),
                                  0.35f + 0.65f * unit(rng) * (0.5f + 0.5f * std::cos(6.2832f * (h + 0.33f))),
                                  0.35f + 0.65f * unit(rng) * (0.5f + 0.5f * std::cos(6.2832f * (h + 0.67f))));

            lightBasePos[i] = pos;
            lightPhase[i]   = unit(rng) * 6.2832f;
            lights[i].posRadius = glm::vec4(pos, radiusForLight(color));
            lights[i].color     = glm::vec4(color, 1.0f);
        }
        std::printf("[L39] 光源半径由衰减反解得到，样例：亮度 %.2f → 半径 %.2f\n",
                    std::max({lights[0].color.r, lights[0].color.g, lights[0].color.b}),
                    lights[0].posRadius.w);
    }

    GLuint lightSsbo = 0;
    glGenBuffers(1, &lightSsbo);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, lightSsbo);
    glBufferData(GL_SHADER_STORAGE_BUFFER,
                 static_cast<GLsizeiptr>(lights.size() * sizeof(Light)),
                 lights.data(), GL_DYNAMIC_DRAW);
    gfx::labelObject(GL_BUFFER, "L39.lightSSBO", lightSsbo);

    // =========================================================================
    // G-Buffer（随窗口尺寸重建）
    // =========================================================================
    GBuffer gbuffer = createGBuffer(window.width(), window.height());

    // =========================================================================
    // 相机与交互
    // =========================================================================
    gfx::Camera camera(glm::vec3(0.0f, 8.0f, 34.0f), glm::vec3(0.0f, 1.0f, 0.0f),
                      -90.0f, -12.0f);
    camera.setMovementSpeed(14.0f);
    camera.setNearFar(0.1f, 200.0f);

    int  mode        = 1;      // 默认延迟渲染
    int  lightCount  = 64;
    int  objectCount = 512;
    bool animate     = true;
    bool showMarkers = true;
    float animTime   = 0.0f;

    window.setResizeCallback([&](int w, int h) {
        if (w <= 0 || h <= 0) return;
        gbuffer = createGBuffer(w, h);
    });

    window.setKeyCallback([&](int key, int, int action, int) {
        if (action != GLFW_PRESS) return;
        if (key == GLFW_KEY_ESCAPE) glfwSetWindowShouldClose(window.handle(), GLFW_TRUE);
        if (key >= GLFW_KEY_1 && key <= GLFW_KEY_6) {
            mode = key - GLFW_KEY_1;
            std::printf("[L39] 模式: %s\n", modeName(mode));
        }
        if (key == GLFW_KEY_EQUAL || key == GLFW_KEY_KP_ADD) {
            lightCount = std::min(lightCount * 2, kMaxLights);
            std::printf("[L39] 光源数: %d\n", lightCount);
        }
        if (key == GLFW_KEY_MINUS || key == GLFW_KEY_KP_SUBTRACT) {
            lightCount = std::max(lightCount / 2, 1);
            std::printf("[L39] 光源数: %d\n", lightCount);
        }
        if (key == GLFW_KEY_LEFT_BRACKET) {
            objectCount = std::max(objectCount / 2, 8);
            std::printf("[L39] 物体数: %d\n", objectCount);
        }
        if (key == GLFW_KEY_RIGHT_BRACKET) {
            objectCount = std::min(objectCount * 2, kMaxObjects);
            std::printf("[L39] 物体数: %d\n", objectCount);
        }
        if (key == GLFW_KEY_SPACE) {
            animate = !animate;
            std::printf("[L39] 光源动画: %s\n", animate ? "开" : "暂停");
        }
        if (key == GLFW_KEY_L) {
            showMarkers = !showMarkers;
            std::printf("[L39] 光源指示球: %s\n", showMarkers ? "显示" : "隐藏");
        }
        if (key == GLFW_KEY_R) {
            geometryPass.tryHotReload();
            lightingPass.tryHotReload();
            forwardPass.tryHotReload();
            debugPass.tryHotReload();
            std::printf("[L39] 着色器已尝试热重载。\n");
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

    // 帧时间的滑动平均。本课要量化的是 GPU 着色开销，所以看的是整帧耗时
    // 而不是 CPU 提交耗时（L36 关注的才是后者）——延迟渲染省的是 GPU 的
    // 重复着色，CPU 侧的 draw call 数量两条路径几乎一样。
    double avgFrameMs = 0.0;
    int frameIndex = 0;

    // 绘制整个场景（几何 pass 与前向 pass 共用，只是 shader 不同）。
    auto drawScene = [&](gfx::Shader& shader) {
        shader.setInt("uAlbedoTex", 0);
        albedoTex->bind(0);

        // 地板
        shader.setMat4("uModel", floorObj.model);
        shader.setMat3("uNormalMatrix", floorObj.normalMatrix);
        shader.setVec3("uTint", floorObj.tint);
        shader.setFloat("uSpecular", floorObj.specular);
        ground.draw();

        for (int i = 0; i < objectCount; ++i) {
            const SceneObject& o = objects[static_cast<size_t>(i)];
            shader.setMat4("uModel", o.model);
            shader.setMat3("uNormalMatrix", o.normalMatrix);
            shader.setVec3("uTint", o.tint);
            shader.setFloat("uSpecular", o.specular);
            meshes[o.meshIndex]->draw();
        }
    };

    window.setFrameCallback([&](float dt) {
        gfx::Camera::Movement m = gfx::Camera::Movement::None;
        if (window.isKeyDown(GLFW_KEY_W)) m |= gfx::Camera::Movement::Forward;
        if (window.isKeyDown(GLFW_KEY_S)) m |= gfx::Camera::Movement::Back;
        if (window.isKeyDown(GLFW_KEY_A)) m |= gfx::Camera::Movement::Left;
        if (window.isKeyDown(GLFW_KEY_D)) m |= gfx::Camera::Movement::Right;
        if (window.isKeyDown(GLFW_KEY_Q)) m |= gfx::Camera::Movement::Down;
        if (window.isKeyDown(GLFW_KEY_E)) m |= gfx::Camera::Movement::Up;
        camera.processKeyboard(m, dt);

        const glm::mat4 view = camera.viewMatrix();
        const glm::mat4 proj = camera.projectionMatrix(window.aspect());

        // ---- 光源动画：每帧更新 SSBO ----------------------------------------
        // 只上传实际在用的那一段（lightCount 个），不必每帧传满 1024 个。
        if (animate) {
            animTime += dt;
            for (int i = 0; i < lightCount; ++i) {
                const float ph = lightPhase[static_cast<size_t>(i)];
                glm::vec3 p = lightBasePos[static_cast<size_t>(i)];
                p.x += std::sin(animTime * 0.45f + ph) * 3.0f;
                p.z += std::cos(animTime * 0.37f + ph) * 3.0f;
                lights[static_cast<size_t>(i)].posRadius =
                    glm::vec4(p, lights[static_cast<size_t>(i)].posRadius.w);
            }
            glBindBuffer(GL_SHADER_STORAGE_BUFFER, lightSsbo);
            glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0,
                            static_cast<GLsizeiptr>(lightCount * sizeof(Light)),
                            lights.data());
        }

        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, lightSsbo);

        if (mode == 0) {
            // =================================================================
            // 路径 A：前向渲染
            // =================================================================
            // 每个物体的每个片元都遍历全部光源。被后来的物体挡住的片元，
            // 那份光照计算白做了——这就是延迟渲染要消灭的浪费。
            gfx::pushDebugGroup("L39.forward");
            glViewport(0, 0, window.width(), window.height());
            glClearColor(0.02f, 0.02f, 0.03f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

            forwardPass.use();
            forwardPass.setMat4("uView", view);
            forwardPass.setMat4("uProjection", proj);
            forwardPass.setVec3("uCamPos", camera.position());
            forwardPass.setInt("uLightCount", lightCount);
            forwardPass.setFloat("uAmbient", 0.06f);
            drawScene(forwardPass);
            gfx::popDebugGroup();
        } else {
            // =================================================================
            // 路径 B：延迟渲染
            // =================================================================
            // ---- ① 几何 pass：填 G-Buffer ----
            gfx::pushDebugGroup("L39.geometry_pass");
            gbuffer.fbo->bind();     // bind() 内部会把 viewport 设成 FBO 尺寸
            // alpha 清成 0 是关键：光照 pass 靠位置图的 alpha 区分
            // 「这个像素有几何」和「这里是背景」。
            glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

            geometryPass.use();
            geometryPass.setMat4("uView", view);
            geometryPass.setMat4("uProjection", proj);
            drawScene(geometryPass);
            gbuffer.fbo->unbind();
            gfx::popDebugGroup();

            // ---- ② 光照 pass / 可视化 pass ----
            glViewport(0, 0, window.width(), window.height());
            // 全屏四边形必须关掉深度测试：它的深度值会被 G-Buffer 里
            // 留下的深度挡掉，忘了关就是一片漆黑。
            glDisable(GL_DEPTH_TEST);

            gbuffer.position->bind(0);
            gbuffer.normal->bind(1);
            gbuffer.albedoSpec->bind(2);

            if (mode == 1) {
                gfx::pushDebugGroup("L39.lighting_pass");
                lightingPass.use();
                lightingPass.setInt("gPosition", 0);
                lightingPass.setInt("gNormal", 1);
                lightingPass.setInt("gAlbedoSpec", 2);
                lightingPass.setInt("uLightCount", lightCount);
                lightingPass.setVec3("uCamPos", camera.position());
                lightingPass.setFloat("uAmbient", 0.06f);
                fullscreen.draw();
                gfx::popDebugGroup();
            } else {
                gfx::pushDebugGroup("L39.gbuffer_debug");
                debugPass.use();
                debugPass.setInt("gPosition", 0);
                debugPass.setInt("gNormal", 1);
                debugPass.setInt("gAlbedoSpec", 2);
                debugPass.setInt("uChannel", mode - 2);
                debugPass.setFloat("uPosScale", 1.0f / (kFieldHalf * 2.0f));
                fullscreen.draw();
                gfx::popDebugGroup();
            }

            glEnable(GL_DEPTH_TEST);

            // ---- ③ 把 G-Buffer 的深度拷回默认帧缓冲 ----
            // 光照 pass 画的是全屏四边形，默认帧缓冲里根本没有场景的深度
            // 信息。要想在延迟结果之上再前向叠加东西（这里是光源指示球，
            // 真实引擎里是透明物体、天空盒、粒子），就得先把几何 pass 的
            // 深度搬过来，否则叠加的物体不会被场景正确遮挡。
            //
            // 注意 glBlitFramebuffer 拷贝深度时要求两边深度格式匹配，且
            // 不能做缩放过滤，所以必须用 GL_NEAREST 且尺寸一致。
            if (showMarkers) {
                glBindFramebuffer(GL_READ_FRAMEBUFFER, gbuffer.fbo->id());
                glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
                glBlitFramebuffer(0, 0, gbuffer.width, gbuffer.height,
                                  0, 0, window.width(), window.height(),
                                  GL_DEPTH_BUFFER_BIT, GL_NEAREST);
                glBindFramebuffer(GL_FRAMEBUFFER, 0);
            }
        }

        // ---- 光源位置指示球（两条路径都叠加，前向绘制）--------------------
        if (showMarkers) {
            gfx::pushDebugGroup("L39.light_markers");
            lightMarker.use();
            lightMarker.setMat4("uView", view);
            lightMarker.setMat4("uProjection", proj);
            for (int i = 0; i < lightCount; ++i) {
                const Light& L = lights[static_cast<size_t>(i)];
                glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(L.posRadius));
                model = glm::scale(model, glm::vec3(0.28f));
                lightMarker.setMat4("uModel", model);
                lightMarker.setVec3("uColor", glm::vec3(L.color));
                marker.draw();
            }
            gfx::popDebugGroup();
        }

        const double frameMs = dt * 1000.0;
        avgFrameMs = (frameIndex == 0) ? frameMs : avgFrameMs * 0.94 + frameMs * 0.06;

        if (++frameIndex % 30 == 0) {
            char title[260];
            std::snprintf(title, sizeof(title),
                          "L39 — 延迟渲染 | %s | %d 物体 | %d 光源 | %.2f ms | %.0f FPS | GB %.1f MB",
                          modeName(mode), objectCount, lightCount, avgFrameMs,
                          avgFrameMs > 0.0 ? 1000.0 / avgFrameMs : 0.0,
                          gbuffer.megabytes());
            glfwSetWindowTitle(window.handle(), title);
        }
    });

    std::printf("[L39] 按 1/2 对比前向与延迟：画面几乎相同，但按 + 增加光源时，\n");
    std::printf("[L39] 前向的帧时间涨得远比延迟快——光源数 × 物体数 vs 光源数 × 像素数。\n");
    std::printf("[L39] 按 3/4/5/6 逐张查看 G-Buffer，这是调试延迟管线的第一手段。\n");
    window.run();

    glDeleteBuffers(1, &lightSsbo);
    return 0;
}
