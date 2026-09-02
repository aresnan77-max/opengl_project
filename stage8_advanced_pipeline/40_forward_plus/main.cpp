// =============================================================================
// L40 — Forward+ Rendering（分块前向渲染）
// =============================================================================
//
// ## 学习目标
//   1. 用计算着色器把屏幕切成 16×16 的 tile，逐块算出「哪些光源照到这里」
//   2. 掌握计算着色器的共享内存（shared）与 barrier() 同步
//   3. 理解深度预 pass 的双重作用：给剔除提供深度、顺带消灭 overdraw
//   4. 三条路径同场对比：纯前向 / Forward+ / tile 光源数热力图
//
// ## 原理
// L39 的延迟渲染用 G-Buffer 把着色降到「每像素一次」，但付出了带宽、
// 透明物体和 MSAA 的代价。Forward+ 走另一条路：**渲染方式不变，只是
// 让每个片元少遍历光源**。
//
// 三个 pass：
//   ① 深度预 pass：只画深度，不着色。
//   ② 剔除 pass（计算着色器）：每个工作组负责一个 tile，先用共享内存的
//      原子操作求出该 tile 的深度范围，构造一个紧紧包住 tile 内几何的
//      六面体，再让 256 个线程分工检测每个光源的包围球是否与它相交，
//      命中的写进该 tile 的光源名单。
//   ③ 着色 pass：正常前向渲染，但片元只遍历自己所在 tile 的名单。
//
// 深度预 pass 不只是为②提供深度。有了它，③里每个像素的深度已经是最终
// 值，配合 glDepthMask(GL_FALSE) + GL_LEQUAL，每个像素实际只会被着色
// 一次——这才让 Forward+ 在着色开销上真正追平了延迟渲染。
//
// ## 常见陷阱
//   1. **barrier() 写在分支里**：barrier() 必须被工作组内所有线程执行到。
//      有线程走不到就是死锁，表现为驱动卡死 / TDR 重启，而不是报错。
//   2. **shared 变量初始化后忘了 barrier**：可能有线程在清零完成前就
//      开始 atomicAdd，结果被清零覆盖，名单随机丢光源。
//   3. **CPU 与 GLSL 的分块参数不一致**：tile 尺寸、tile 数量、
//      名单容量三处必须完全对齐（本课用 kTileSize / kMaxLightsPerTile
//      两个常量约束，并在着色器里写死同样的值）。差一点就会读到邻居
//      tile 的名单，画面出现规则方格状的光照错误。
//   4. **深度纹理同时被采样和作为附件**：剔除 pass 采样深度纹理时，
//      必须先解绑那个 FBO，否则是「同一纹理同时读写」的未定义行为。
//   5. **忘了 glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT)**：
//      计算着色器写完名单，片元着色器立刻要读，中间必须有屏障。
//   6. **窗口缩放后没重建 tile 缓冲**：tile 数量随分辨率变化，缓冲不重建
//      就会越界写显存。
//
// ## 操作方式
//   1 / 2 / 3   纯前向 / Forward+ / tile 光源数热力图
//   + / -       光源数量翻倍 / 减半
//   [ / ]       物体数量减半 / 翻倍
//   P           开关深度预 pass（关掉后能看到 overdraw 造成的额外开销）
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
constexpr int kMaxObjects = 1024;

// 分块参数。这三个常量必须与 light_cull.comp / forward_plus.frag 里的
// 值严格一致——GLSL 那边是写死的 local_size 16×16 与 kMaxLightsPerTile。
constexpr int kTileSize          = 16;
constexpr int kMaxLightsPerTile  = 256;

struct Light {
    glm::vec4 posRadius;
    glm::vec4 color;
};
static_assert(sizeof(Light) == 32, "Light 布局需与 GLSL std430 一致");

struct SceneObject {
    glm::mat4 model{1.0f};
    glm::mat3 normalMatrix{1.0f};
    glm::vec3 tint{1.0f};
    float     specular = 0.5f;
    int       meshIndex = 0;
};

constexpr float kAttLinear    = 0.09f;
constexpr float kAttQuadratic = 0.032f;

/// 与 L39 相同：由亮度阈值反解光源影响半径。
float radiusForLight(const glm::vec3& color) {
    const float lightMax = std::max({color.r, color.g, color.b});
    const float disc = kAttLinear * kAttLinear
                     - 4.0f * kAttQuadratic * (1.0f - lightMax * 256.0f / 5.0f);
    if (disc <= 0.0f) return 1.0f;
    return (-kAttLinear + std::sqrt(disc)) / (2.0f * kAttQuadratic);
}

const char* modeName(int mode) {
    switch (mode) {
        case 0:  return "纯前向";
        case 1:  return "Forward+";
        default: return "tile 光源数热力图";
    }
}

/// 离屏渲染目标：一张颜色纹理 + 一张**可采样的深度纹理**。
///
/// 深度必须是纹理而不是渲染缓冲（RBO）——剔除用的计算着色器要
/// texelFetch 它。RBO 不能被采样，这是两者的关键区别。
struct RenderTarget {
    std::unique_ptr<gfx::Framebuffer> fbo;
    gfx::TexturePtr color;
    gfx::TexturePtr depth;
    int width = 0;
    int height = 0;
};

void forceNearest(const gfx::TexturePtr& tex) {
    glBindTexture(GL_TEXTURE_2D, tex->id());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, 0);
}

RenderTarget createRenderTarget(int width, int height) {
    RenderTarget rt;
    rt.width  = width;
    rt.height = height;

    rt.color = gfx::Texture::createEmpty2D(width, height, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE);
    // 32 位浮点深度：剔除要用它反推视图空间距离，精度越高分块范围越准。
    rt.depth = gfx::Texture::createEmpty2D(width, height, GL_DEPTH_COMPONENT32F,
                                          GL_DEPTH_COMPONENT, GL_FLOAT);
    forceNearest(rt.color);
    forceNearest(rt.depth);

    rt.fbo = std::make_unique<gfx::Framebuffer>(width, height);
    rt.fbo->bind();
    rt.fbo->attachColor(rt.color);
    rt.fbo->attachDepthTexture(rt.depth);
    rt.fbo->unbind();
    rt.fbo->checkComplete("L40.renderTarget");
    return rt;
}

/// 分块相关的两个 SSBO。tile 数量随分辨率变化，所以要能整套重建。
struct TileBuffers {
    GLuint lightIndices = 0;   // uint[tileCount * kMaxLightsPerTile]
    GLuint counts       = 0;   // uint[tileCount]
    glm::ivec2 tileCount{0};

    [[nodiscard]] int total() const { return tileCount.x * tileCount.y; }

    void destroy() {
        if (lightIndices) glDeleteBuffers(1, &lightIndices);
        if (counts)       glDeleteBuffers(1, &counts);
        lightIndices = counts = 0;
    }
};

TileBuffers createTileBuffers(int width, int height) {
    TileBuffers tb;
    // 向上取整：屏幕边缘不足一整块的部分也需要一个 tile 来覆盖。
    tb.tileCount = glm::ivec2((width  + kTileSize - 1) / kTileSize,
                              (height + kTileSize - 1) / kTileSize);
    const int total = tb.total();

    glGenBuffers(1, &tb.lightIndices);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, tb.lightIndices);
    glBufferData(GL_SHADER_STORAGE_BUFFER,
                 static_cast<GLsizeiptr>(total) * kMaxLightsPerTile * sizeof(GLuint),
                 nullptr, GL_DYNAMIC_COPY);
    gfx::labelObject(GL_BUFFER, "L40.tileLightIndices", tb.lightIndices);

    glGenBuffers(1, &tb.counts);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, tb.counts);
    glBufferData(GL_SHADER_STORAGE_BUFFER,
                 static_cast<GLsizeiptr>(total) * sizeof(GLuint),
                 nullptr, GL_DYNAMIC_COPY);
    gfx::labelObject(GL_BUFFER, "L40.tileLightCount", tb.counts);

    const double mb = static_cast<double>(total) * kMaxLightsPerTile * sizeof(GLuint)
                    / (1024.0 * 1024.0);
    std::printf("[L40] 分块缓冲重建：%d×%d = %d 个 tile，名单占 %.1f MB\n",
                tb.tileCount.x, tb.tileCount.y, total, mb);
    return tb;
}

}  // namespace

int main() {
    gfx::Window::Config cfg;
    cfg.title  = "L40 — Forward+ Rendering";
    cfg.width  = 1280;
    cfg.height = 720;
    cfg.vsync  = false;   // 同 L39：要靠帧时间对比路径开销
    gfx::Window window(cfg);

    gfx::enableDebugOutput();

    GLint maxSharedMemory = 0;
    glGetIntegerv(GL_MAX_COMPUTE_SHARED_MEMORY_SIZE, &maxSharedMemory);
    // 本课的共享内存用量：3 个 uint + 256 个 uint 的名单 ≈ 1036 字节。
    std::printf("[L40] GL_MAX_COMPUTE_SHARED_MEMORY_SIZE = %d 字节，本课约需 %zu 字节\n",
                maxSharedMemory, (kMaxLightsPerTile + 3) * sizeof(GLuint));

    // =========================================================================
    // 着色器
    // =========================================================================
    const std::string sh = "assets/shaders/";
    gfx::Shader depthPass(sh + "gbuffer.vert", sh + "depth_only.frag");
    gfx::Shader shadePass(sh + "gbuffer.vert", sh + "forward_plus.frag");
    gfx::Shader lightMarker(sh + "flat.vert",  sh + "flat.frag");
    gfx::Shader culler = gfx::Shader::computeFromFile(sh + "light_cull.comp");
    if (!depthPass.valid() || !shadePass.valid() || !lightMarker.valid() || !culler.valid()) {
        std::fprintf(stderr, "[L40] 着色器编译失败。\n");
        return 1;
    }

    // =========================================================================
    // 网格与贴图
    // =========================================================================
    gfx::Mesh cube(gfx::geometry::cube(1.0f), "L40.cube");
    gfx::Mesh sphere(gfx::geometry::sphere(0.5f, 24, 12), "L40.sphere");
    gfx::Mesh torus(gfx::geometry::torus(0.35f, 0.15f, 24, 12), "L40.torus");
    gfx::Mesh ground(gfx::geometry::plane(1.0f, 1.0f, 1, 1), "L40.ground");
    gfx::Mesh marker(gfx::geometry::sphere(0.5f, 8, 6), "L40.lightMarker");
    const gfx::Mesh* meshes[3] = {&cube, &sphere, &torus};

    gfx::TexturePtr albedoTex =
        gfx::Texture::loadFromFile("assets/models/cube/checker.png", true, true);
    if (!albedoTex) {
        std::fprintf(stderr, "[L40] 贴图加载失败。\n");
        return 1;
    }

    // =========================================================================
    // 场景
    // =========================================================================
    constexpr float kFieldHalf = 20.0f;

    std::vector<SceneObject> objects;
    objects.reserve(kMaxObjects);
    {
        std::mt19937 rng(20260815);
        std::uniform_real_distribution<float> unit(0.0f, 1.0f);
        std::uniform_real_distribution<float> signed01(-1.0f, 1.0f);

        for (int i = 0; i < kMaxObjects; ++i) {
            SceneObject o;
            const glm::vec3 pos(signed01(rng) * kFieldHalf,
                                unit(rng) * 4.5f + 0.5f,
                                signed01(rng) * kFieldHalf);
            const float scale = 0.6f + unit(rng) * 1.0f;
            o.model = glm::translate(glm::mat4(1.0f), pos);
            o.model = glm::rotate(o.model, unit(rng) * 6.2832f,
                                  glm::normalize(glm::vec3(signed01(rng),
                                                           signed01(rng) + 0.1f,
                                                           signed01(rng))));
            o.model = glm::scale(o.model, glm::vec3(scale, scale * 0.85f, scale));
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

    SceneObject floorObj;
    floorObj.model = glm::scale(glm::mat4(1.0f),
                                glm::vec3(kFieldHalf * 2.6f, 1.0f, kFieldHalf * 2.6f));
    floorObj.normalMatrix = glm::transpose(glm::inverse(glm::mat3(floorObj.model)));
    floorObj.tint     = glm::vec3(0.75f);
    floorObj.specular = 0.15f;

    // =========================================================================
    // 光源
    // =========================================================================
    std::vector<Light> lights(kMaxLights);
    std::vector<glm::vec3> lightBasePos(kMaxLights);
    std::vector<float> lightPhase(kMaxLights);
    {
        std::mt19937 rng(909);
        std::uniform_real_distribution<float> unit(0.0f, 1.0f);
        std::uniform_real_distribution<float> signed01(-1.0f, 1.0f);
        for (int i = 0; i < kMaxLights; ++i) {
            const glm::vec3 pos(signed01(rng) * kFieldHalf,
                                0.8f + unit(rng) * 4.5f,
                                signed01(rng) * kFieldHalf);
            const float h = unit(rng);
            const glm::vec3 color(0.4f + 0.6f * (0.5f + 0.5f * std::cos(6.2832f * h)),
                                  0.4f + 0.6f * (0.5f + 0.5f * std::cos(6.2832f * (h + 0.33f))),
                                  0.4f + 0.6f * (0.5f + 0.5f * std::cos(6.2832f * (h + 0.67f))));
            lightBasePos[i] = pos;
            lightPhase[i]   = unit(rng) * 6.2832f;
            lights[i].posRadius = glm::vec4(pos, radiusForLight(color));
            lights[i].color     = glm::vec4(color, 1.0f);
        }
    }

    GLuint lightSsbo = 0;
    glGenBuffers(1, &lightSsbo);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, lightSsbo);
    glBufferData(GL_SHADER_STORAGE_BUFFER,
                 static_cast<GLsizeiptr>(lights.size() * sizeof(Light)),
                 lights.data(), GL_DYNAMIC_DRAW);
    gfx::labelObject(GL_BUFFER, "L40.lightSSBO", lightSsbo);

    // =========================================================================
    // 渲染目标与分块缓冲
    // =========================================================================
    RenderTarget rt = createRenderTarget(window.width(), window.height());
    TileBuffers  tiles = createTileBuffers(window.width(), window.height());

    // =========================================================================
    // 相机与交互
    // =========================================================================
    gfx::Camera camera(glm::vec3(0.0f, 7.0f, 30.0f), glm::vec3(0.0f, 1.0f, 0.0f),
                      -90.0f, -12.0f);
    camera.setMovementSpeed(14.0f);
    camera.setNearFar(0.5f, 150.0f);   // 近平面别太小：深度精度直接影响分块的深度范围

    int  mode        = 1;
    int  lightCount  = 128;
    int  objectCount = 384;
    bool animate     = true;
    bool showMarkers = false;
    bool useDepthPrepass = true;
    float animTime   = 0.0f;

    window.setResizeCallback([&](int w, int h) {
        if (w <= 0 || h <= 0) return;
        rt = createRenderTarget(w, h);
        tiles.destroy();
        tiles = createTileBuffers(w, h);
    });

    window.setKeyCallback([&](int key, int, int action, int) {
        if (action != GLFW_PRESS) return;
        if (key == GLFW_KEY_ESCAPE) glfwSetWindowShouldClose(window.handle(), GLFW_TRUE);
        if (key >= GLFW_KEY_1 && key <= GLFW_KEY_3) {
            mode = key - GLFW_KEY_1;
            std::printf("[L40] 模式: %s\n", modeName(mode));
        }
        if (key == GLFW_KEY_EQUAL || key == GLFW_KEY_KP_ADD) {
            lightCount = std::min(lightCount * 2, kMaxLights);
            std::printf("[L40] 光源数: %d\n", lightCount);
        }
        if (key == GLFW_KEY_MINUS || key == GLFW_KEY_KP_SUBTRACT) {
            lightCount = std::max(lightCount / 2, 1);
            std::printf("[L40] 光源数: %d\n", lightCount);
        }
        if (key == GLFW_KEY_LEFT_BRACKET) {
            objectCount = std::max(objectCount / 2, 8);
            std::printf("[L40] 物体数: %d\n", objectCount);
        }
        if (key == GLFW_KEY_RIGHT_BRACKET) {
            objectCount = std::min(objectCount * 2, kMaxObjects);
            std::printf("[L40] 物体数: %d\n", objectCount);
        }
        if (key == GLFW_KEY_P) {
            useDepthPrepass = !useDepthPrepass;
            std::printf("[L40] 深度预 pass: %s%s\n", useDepthPrepass ? "开" : "关",
                        useDepthPrepass ? "" : "（剔除退化为使用上一帧深度，且 overdraw 回归）");
        }
        if (key == GLFW_KEY_SPACE) {
            animate = !animate;
            std::printf("[L40] 光源动画: %s\n", animate ? "开" : "暂停");
        }
        if (key == GLFW_KEY_L) {
            showMarkers = !showMarkers;
            std::printf("[L40] 光源指示球: %s\n", showMarkers ? "显示" : "隐藏");
        }
        if (key == GLFW_KEY_R) {
            depthPass.tryHotReload();
            shadePass.tryHotReload();
            culler.tryHotReload();
            std::printf("[L40] 着色器已尝试热重载。\n");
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

    double avgFrameMs = 0.0;
    int frameIndex = 0;
    double avgLightsPerTile = 0.0;
    unsigned maxLightsPerTileSeen = 0;
    std::vector<GLuint> countReadback;

    /// 提交整个场景。prepass 只需要位置，所以不设材质 uniform——否则
    /// depth_only.frag 里不存在的 uniform 会触发一堆 "not found" 警告。
    auto drawScene = [&](gfx::Shader& shader, bool withMaterial) {
        if (withMaterial) {
            shader.setInt("uAlbedoTex", 0);
            albedoTex->bind(0);
        }

        auto submit = [&](const SceneObject& o, const gfx::Mesh& mesh) {
            shader.setMat4("uModel", o.model);
            if (withMaterial) {
                shader.setMat3("uNormalMatrix", o.normalMatrix);
                shader.setVec3("uTint", o.tint);
                shader.setFloat("uSpecular", o.specular);
            }
            mesh.draw();
        };

        submit(floorObj, ground);
        for (int i = 0; i < objectCount; ++i) {
            const SceneObject& o = objects[static_cast<size_t>(i)];
            submit(o, *meshes[o.meshIndex]);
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

        // ---- 光源动画 --------------------------------------------------------
        if (animate) {
            animTime += dt;
            for (int i = 0; i < lightCount; ++i) {
                const float ph = lightPhase[static_cast<size_t>(i)];
                glm::vec3 p = lightBasePos[static_cast<size_t>(i)];
                p.x += std::sin(animTime * 0.5f + ph) * 3.0f;
                p.z += std::cos(animTime * 0.4f + ph) * 3.0f;
                lights[static_cast<size_t>(i)].posRadius =
                    glm::vec4(p, lights[static_cast<size_t>(i)].posRadius.w);
            }
            glBindBuffer(GL_SHADER_STORAGE_BUFFER, lightSsbo);
            glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0,
                            static_cast<GLsizeiptr>(lightCount * sizeof(Light)),
                            lights.data());
        }

        // =====================================================================
        // ① 深度预 pass
        // =====================================================================
        rt.fbo->bind();
        glDepthMask(GL_TRUE);
        glDepthFunc(GL_LESS);
        glClearColor(0.02f, 0.02f, 0.03f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        if (useDepthPrepass) {
            gfx::pushDebugGroup("L40.depth_prepass");
            depthPass.use();
            depthPass.setMat4("uView", view);
            depthPass.setMat4("uProjection", proj);
            drawScene(depthPass, /*withMaterial=*/false);
            gfx::popDebugGroup();
        }
        // 必须解绑：下一步计算着色器要采样这张深度纹理，而它此刻还是
        // 当前 FBO 的深度附件。同一张纹理同时作为附件和采样源是未定义行为。
        rt.fbo->unbind();

        // =====================================================================
        // ② 剔除 pass：每个 tile 一个工作组
        // =====================================================================
        if (mode != 0) {
            gfx::pushDebugGroup("L40.light_cull");
            culler.use();
            culler.setInt("uDepthTex", 0);
            rt.depth->bind(0);
            culler.setMat4("uView", view);
            culler.setMat4("uProjection", proj);
            culler.setInt("uLightCount", lightCount);
            culler.setFloat("uNear", camera.near());
            culler.setFloat("uFar", camera.far());
            glUniform2i(glGetUniformLocation(culler.id(), "uScreenSize"),
                        rt.width, rt.height);
            glUniform2i(glGetUniformLocation(culler.id(), "uTileCount"),
                        tiles.tileCount.x, tiles.tileCount.y);

            glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, lightSsbo);
            glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, tiles.lightIndices);
            glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, tiles.counts);

            // 一个工作组 = 一个 tile。工作组内是 16×16 个线程，正好覆盖
            // tile 里的每个像素，所以这里派发的组数就是 tile 数。
            culler.dispatch(static_cast<GLuint>(tiles.tileCount.x),
                            static_cast<GLuint>(tiles.tileCount.y), 1);

            // 计算着色器写的是 SSBO，接下来片元着色器要读它 —— 必须有屏障。
            glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);
            gfx::popDebugGroup();
        }

        // =====================================================================
        // ③ 着色 pass
        // =====================================================================
        gfx::pushDebugGroup("L40.shading");
        rt.fbo->bind();

        if (useDepthPrepass) {
            // 深度已经是最终值：关掉深度写入、改用 LEQUAL，让每个像素
            // 只有「深度恰好等于预 pass 结果」的那一个片元通过着色。
            // 这就消灭了 overdraw——Forward+ 能追平延迟渲染的关键一步。
            //
            // 工业界常用 GL_EQUAL 更严格，但要求两个 pass 的顶点位置计算
            // 逐位一致。两个 pass 用的是不同 program（片元着色器不同），
            // 编译器有可能给出细微不同的浮点结果，导致整片深度测试失败、
            // 画面全黑。GLSL 的 invariant 关键字就是为此而生。这里用
            // LEQUAL：同样能免掉重复着色，且不依赖逐位一致。
            glDepthMask(GL_FALSE);
            glDepthFunc(GL_LEQUAL);
        } else {
            glDepthMask(GL_TRUE);
            glDepthFunc(GL_LESS);
        }

        shadePass.use();
        shadePass.setMat4("uView", view);
        shadePass.setMat4("uProjection", proj);
        shadePass.setVec3("uCamPos", camera.position());
        shadePass.setFloat("uAmbient", 0.06f);
        shadePass.setInt("uLightCount", lightCount);
        shadePass.setInt("uTileSize", kTileSize);
        shadePass.setInt("uMode", mode);
        glUniform2i(glGetUniformLocation(shadePass.id(), "uTileCount"),
                    tiles.tileCount.x, tiles.tileCount.y);

        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, lightSsbo);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, tiles.lightIndices);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, tiles.counts);

        drawScene(shadePass, /*withMaterial=*/true);

        // 光源指示球：热力图模式下不画，免得挡住配色。
        if (showMarkers && mode != 2) {
            glDepthMask(GL_TRUE);
            glDepthFunc(GL_LESS);
            lightMarker.use();
            lightMarker.setMat4("uView", view);
            lightMarker.setMat4("uProjection", proj);
            for (int i = 0; i < lightCount; ++i) {
                const Light& L = lights[static_cast<size_t>(i)];
                glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(L.posRadius));
                model = glm::scale(model, glm::vec3(0.25f));
                lightMarker.setMat4("uModel", model);
                lightMarker.setVec3("uColor", glm::vec3(L.color));
                marker.draw();
            }
        }

        rt.fbo->unbind();
        gfx::popDebugGroup();

        // 深度写入状态恢复默认，避免影响下一帧的清屏与预 pass。
        glDepthMask(GL_TRUE);
        glDepthFunc(GL_LESS);

        // ---- 把离屏结果拷到屏幕 ---------------------------------------------
        glBindFramebuffer(GL_READ_FRAMEBUFFER, rt.fbo->id());
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        glBlitFramebuffer(0, 0, rt.width, rt.height,
                          0, 0, window.width(), window.height(),
                          GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);

        const double frameMs = dt * 1000.0;
        avgFrameMs = (frameIndex == 0) ? frameMs : avgFrameMs * 0.94 + frameMs * 0.06;

        // ---- 剔除效率统计（低频回读，仅为教学显示）--------------------------
        // glGetBufferSubData 会强制 CPU 等 GPU（L35 讲过的管线停顿），
        // 真实引擎绝不会每帧这么干。这里每 30 帧一次，用来直观展示
        // 「上千个光源里，每个 tile 平均只需处理几个」。
        if (mode != 0 && frameIndex % 30 == 0 && tiles.total() > 0) {
            countReadback.resize(static_cast<size_t>(tiles.total()));
            glBindBuffer(GL_SHADER_STORAGE_BUFFER, tiles.counts);
            glGetBufferSubData(GL_SHADER_STORAGE_BUFFER, 0,
                               static_cast<GLsizeiptr>(countReadback.size() * sizeof(GLuint)),
                               countReadback.data());
            unsigned long long sum = 0;
            unsigned peak = 0;
            for (const GLuint c : countReadback) {
                sum += c;
                peak = std::max(peak, c);
            }
            avgLightsPerTile = static_cast<double>(sum) / countReadback.size();
            maxLightsPerTileSeen = peak;
        }

        if (++frameIndex % 30 == 0) {
            char title[300];
            std::snprintf(title, sizeof(title),
                          "L40 — Forward+ | %s | %d 物体 | %d 光源 | tile 均 %.1f / 峰 %u"
                          " | 预pass %s | %.2f ms | %.0f FPS",
                          modeName(mode), objectCount, lightCount,
                          avgLightsPerTile, maxLightsPerTileSeen,
                          useDepthPrepass ? "开" : "关",
                          avgFrameMs, avgFrameMs > 0.0 ? 1000.0 / avgFrameMs : 0.0);
            glfwSetWindowTitle(window.handle(), title);
        }
    });

    std::printf("[L40] 按 1/2 对比纯前向与 Forward+：光源越多差距越明显。\n");
    std::printf("[L40] 按 3 看热力图——蓝色区域几乎没有光源要算，这就是剔除省下的开销。\n");
    std::printf("[L40] 标题栏的「tile 均 x / 峰 y」直接量化了剔除效率：\n");
    std::printf("[L40] 全场 %d 个光源，但每个 tile 平均只需处理其中几个。\n", kMaxLights);
    window.run();

    tiles.destroy();
    glDeleteBuffers(1, &lightSsbo);
    return 0;
}
