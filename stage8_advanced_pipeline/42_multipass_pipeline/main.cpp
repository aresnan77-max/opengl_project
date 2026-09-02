// =============================================================================
// L42 — Multi-pass Pipeline（多遍管线整合）
// =============================================================================
//
// ## 学习目标
//   1. 把 L26 的阴影、L39 的延迟着色、L41 的 SSAO/Bloom 组装成一条完整管线
//   2. 用显式的 pass 列表管理执行顺序、资源依赖与开关
//   3. 亲手观察「关掉某一个 pass」会让画面如何降级——依赖关系一目了然
//   4. 认识多 pass 管线最大的 bug 来源：GL 状态泄漏
//
// ## 原理
// 前面每一课都是「一个技术点 + 一两个 pass」。真实引擎的一帧是几十个
// pass 串起来的，每个 pass 读几张纹理、写几张纹理。当 pass 数量上去之后，
// 三件事会立刻变成主要矛盾：
//
//   **① 顺序**：SSAO 必须在 G-Buffer 之后、光照之前；bloom 必须在光照
//      之后、合成之前。顺序错了不会报错，只会画错——而且往往错得很微妙
//      （比如用上一帧的数据，画面看着「差不多对」但会滞后一帧）。
//
//   **② 依赖**：pass 之间是通过共享纹理隐式耦合的。A 写 gPosition、
//      B 读 gPosition，代码里这两处可能隔着几百行。现代引擎为此发明了
//      RenderGraph：让每个 pass **声明**自己读什么、写什么，框架自动推导
//      顺序、自动插入屏障、自动复用显存。本课的 Pass 结构体就是它的雏形——
//      把 consumes / produces 写成字段，虽然还没有自动推导，但已经能把
//      依赖关系打印出来（按 G 键）。
//
//   **③ 状态**：OpenGL 是个巨大的全局状态机。上一个 pass 改了 viewport、
//      深度函数、混合模式、面剔除，下一个 pass 会原封不动地继承。这就是
//      多 pass 管线里最难查的一类 bug：症状出现在 B，病根在 A。
//      本课用按键 X 把这个坑做成可复现的演示。
//
// 本课的 7 个 pass 及其依赖：
//   ① Shadow      写 shadowMap                      （从太阳视角画深度）
//   ② G-Buffer    写 gPosition / gNormal / gAlbedo
//   ③ SSAO        读 gPosition, gNormal → 写 ssao
//   ④ SSAO Blur   读 ssao              → 写 ssaoBlur
//   ⑤ Lighting    读 上面全部 + 光源SSBO → 写 hdrScene, hdrBright
//   ⑥ Bloom       读 hdrBright          → 写 bloomTex（半分辨率 ping-pong）
//   ⑦ Composite   读 hdrScene, bloomTex → 写 默认帧缓冲
//
// ## 常见陷阱
//   1. **状态泄漏**（本课重点，按 X 复现）：bloom 跑在半分辨率上，会把
//      viewport 改小。合成 pass 若不把 viewport 设回全屏，画面只占左下角
//      四分之一。这是最经典的多 pass 事故，几乎每个人都会踩一次。
//   2. **忘了解绑 FBO 就采样它的附件**：同一张纹理同时是渲染目标和采样源
//      是未定义行为。本课每个 pass 结束都显式 unbind。
//   3. **pass 被禁用后资源里是上一帧的数据**：不清屏也不绘制，纹理内容
//      不会消失。这既是本课演示降级的手段，也是真实引擎里「时序 bug」的
//      来源——一个 pass 条件性跳过，下游却照读不误，画面就滞后一帧。
//   4. **共享资源的尺寸不一致**：bloom 是半分辨率，其余是全分辨率。
//      采样时靠归一化 UV 自动对齐，但 glBlitFramebuffer / glViewport
//      要用像素单位，写错就错位。
//   5. **阴影贴图的正交范围与场景不匹配**：范围太大 → 阴影糊；太小 →
//      远处物体没有阴影。这个范围必须跟着场景包围盒算，不能拍脑袋写死。
//
// ## 操作方式
//   F1 ~ F7      逐个开关 7 个 pass（关掉后终端会打印它的后果）
//   G            打印管线拓扑（每个 pass 读什么、写什么）
//   X            模拟 viewport 状态泄漏（需 Bloom pass 开启）
//   1 / 2 / 3 / 4  最终画面 / 阴影贴图 / SSAO / 亮部图
//   T            切换色调映射（Reinhard / ACES）
//   , / .        Bloom 强度 -/+
//   - / =        曝光 -/+
//   空格          暂停光源动画
//   R            热重载着色器
//   WASD + 鼠标  移动视角，滚轮缩放
//   ESC          退出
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
#include <array>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace {

constexpr int kSsaoKernelSize = 64;
constexpr int kNoiseDim       = 4;
constexpr int kShadowMapSize  = 2048;

struct Light {
    glm::vec4 posRadius;
    glm::vec4 color;
};
static_assert(sizeof(Light) == 32, "Light 布局需与 GLSL std430 一致");

struct SceneObject {
    glm::mat4 model{1.0f};
    glm::mat3 normalMatrix{1.0f};
    glm::vec3 tint{1.0f};
    float     specular = 0.4f;
    int       meshIndex = 0;
};

constexpr float kAttLinear    = 0.09f;
constexpr float kAttQuadratic = 0.032f;

float radiusForLight(const glm::vec3& color) {
    const float lightMax = std::max({color.r, color.g, color.b});
    const float disc = kAttLinear * kAttLinear
                     - 4.0f * kAttQuadratic * (1.0f - lightMax * 256.0f / 5.0f);
    if (disc <= 0.0f) return 1.0f;
    return std::min((-kAttLinear + std::sqrt(disc)) / (2.0f * kAttQuadratic), 40.0f);
}

void forceNearest(const gfx::TexturePtr& tex) {
    glBindTexture(GL_TEXTURE_2D, tex->id());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, 0);
}

/// 管线中的一个 pass。
///
/// consumes / produces 只是给人看的字符串，但把它们写下来这件事本身就有
/// 价值：一旦要求每个 pass 显式声明输入输出，顺序错误和悬空依赖在写代码
/// 的时候就暴露了，不用等到画面出错。RenderGraph 把这两个字段变成真正的
/// 资源句柄，于是框架能自动排序、自动复用显存、自动插屏障。
struct Pass {
    const char* name;
    const char* consumes;
    const char* produces;
    const char* ifDisabled;      // 关掉它的后果，按键时打印给读者看
    bool enabled = true;
    std::function<void()> run;
};

// =============================================================================
// 离屏资源：整条管线共享的一套纹理
// =============================================================================

struct Offscreen {
    // G-Buffer
    std::unique_ptr<gfx::Framebuffer> gbufferFbo;
    gfx::TexturePtr gPosition, gNormal, gAlbedoSpec;
    // SSAO 与它的模糊结果
    std::unique_ptr<gfx::Framebuffer> ssaoFbo, ssaoBlurFbo;
    gfx::TexturePtr ssaoTex, ssaoBlurTex;
    // HDR 光照结果（MRT）
    std::unique_ptr<gfx::Framebuffer> hdrFbo;
    gfx::TexturePtr hdrScene, hdrBright;
    // Bloom ping-pong（半分辨率）
    std::array<std::unique_ptr<gfx::Framebuffer>, 2> bloomFbo;
    std::array<gfx::TexturePtr, 2> bloomTex;

    int width = 0, height = 0;
    int bloomWidth = 0, bloomHeight = 0;
};

Offscreen createOffscreen(int width, int height) {
    Offscreen os;
    os.width  = width;
    os.height = height;
    os.bloomWidth  = std::max(1, width / 2);
    os.bloomHeight = std::max(1, height / 2);

    os.gPosition   = gfx::Texture::createEmpty2D(width, height, GL_RGBA16F, GL_RGBA, GL_FLOAT);
    os.gNormal     = gfx::Texture::createEmpty2D(width, height, GL_RGBA16F, GL_RGBA, GL_FLOAT);
    os.gAlbedoSpec = gfx::Texture::createEmpty2D(width, height, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE);
    forceNearest(os.gPosition);
    forceNearest(os.gNormal);
    forceNearest(os.gAlbedoSpec);
    os.gbufferFbo = std::make_unique<gfx::Framebuffer>(width, height);
    os.gbufferFbo->bind();
    os.gbufferFbo->attachColor(os.gPosition);
    os.gbufferFbo->attachColor(os.gNormal);
    os.gbufferFbo->attachColor(os.gAlbedoSpec);
    os.gbufferFbo->attachDepthStencil();
    os.gbufferFbo->unbind();
    os.gbufferFbo->checkComplete("L42.gbuffer");

    os.ssaoTex = gfx::Texture::createEmpty2D(width, height, GL_R16F, GL_RED, GL_FLOAT);
    forceNearest(os.ssaoTex);
    os.ssaoFbo = std::make_unique<gfx::Framebuffer>(width, height);
    os.ssaoFbo->bind();
    os.ssaoFbo->attachColor(os.ssaoTex);
    os.ssaoFbo->unbind();
    os.ssaoFbo->checkComplete("L42.ssao");

    os.ssaoBlurTex = gfx::Texture::createEmpty2D(width, height, GL_R16F, GL_RED, GL_FLOAT);
    forceNearest(os.ssaoBlurTex);
    os.ssaoBlurFbo = std::make_unique<gfx::Framebuffer>(width, height);
    os.ssaoBlurFbo->bind();
    os.ssaoBlurFbo->attachColor(os.ssaoBlurTex);
    os.ssaoBlurFbo->unbind();
    os.ssaoBlurFbo->checkComplete("L42.ssaoBlur");

    os.hdrScene  = gfx::Texture::createEmpty2D(width, height, GL_RGBA16F, GL_RGBA, GL_FLOAT);
    os.hdrBright = gfx::Texture::createEmpty2D(width, height, GL_RGBA16F, GL_RGBA, GL_FLOAT);
    os.hdrFbo = std::make_unique<gfx::Framebuffer>(width, height);
    os.hdrFbo->bind();
    os.hdrFbo->attachColor(os.hdrScene);
    os.hdrFbo->attachColor(os.hdrBright);
    os.hdrFbo->attachDepthStencil();
    os.hdrFbo->unbind();
    os.hdrFbo->checkComplete("L42.hdr");

    for (int i = 0; i < 2; ++i) {
        os.bloomTex[static_cast<size_t>(i)] =
            gfx::Texture::createEmpty2D(os.bloomWidth, os.bloomHeight, GL_RGBA16F,
                                       GL_RGBA, GL_FLOAT);
        auto fbo = std::make_unique<gfx::Framebuffer>(os.bloomWidth, os.bloomHeight);
        fbo->bind();
        fbo->attachColor(os.bloomTex[static_cast<size_t>(i)]);
        fbo->unbind();
        fbo->checkComplete(i == 0 ? "L42.bloom0" : "L42.bloom1");
        os.bloomFbo[static_cast<size_t>(i)] = std::move(fbo);
    }

    std::printf("[L42] 离屏资源重建：%d×%d（bloom 链 %d×%d）\n",
                width, height, os.bloomWidth, os.bloomHeight);
    return os;
}

std::vector<glm::vec3> makeSsaoKernel(int count) {
    std::mt19937 rng(42042);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    std::vector<glm::vec3> kernel;
    kernel.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        glm::vec3 s(unit(rng) * 2.0f - 1.0f, unit(rng) * 2.0f - 1.0f, unit(rng));
        s = glm::normalize(s) * unit(rng);
        float scale = static_cast<float>(i) / static_cast<float>(count);
        scale = 0.1f + 0.9f * scale * scale;
        kernel.push_back(s * scale);
    }
    return kernel;
}

gfx::TexturePtr makeNoiseTexture() {
    std::mt19937 rng(909042);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    std::vector<glm::vec3> noise;
    noise.reserve(static_cast<size_t>(kNoiseDim * kNoiseDim));
    for (int i = 0; i < kNoiseDim * kNoiseDim; ++i) {
        noise.emplace_back(unit(rng) * 2.0f - 1.0f, unit(rng) * 2.0f - 1.0f, 0.0f);
    }
    auto tex = gfx::Texture::createEmpty2D(kNoiseDim, kNoiseDim, GL_RGBA16F, GL_RGB, GL_FLOAT);
    glBindTexture(GL_TEXTURE_2D, tex->id());
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, kNoiseDim, kNoiseDim, GL_RGB, GL_FLOAT,
                    noise.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);   // 必须 REPEAT
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, 0);
    gfx::labelObject(GL_TEXTURE, "L42.ssaoNoise", tex->id());
    return tex;
}

}  // namespace

int main() {
    gfx::Window::Config cfg;
    cfg.title  = "L42 — Multi-pass Pipeline";
    cfg.width  = 1280;
    cfg.height = 720;
    gfx::Window window(cfg);

    gfx::enableDebugOutput();

    // =========================================================================
    // 着色器：整条管线用到 7 个 program
    // =========================================================================
    const std::string sh = "assets/shaders/";
    gfx::Shader shadowPass  (sh + "shadow_depth.vert", sh + "shadow_depth.frag");
    gfx::Shader geometryPass(sh + "gbuffer.vert",      sh + "gbuffer.frag");
    gfx::Shader ssaoPass    (sh + "post.vert",         sh + "ssao.frag");
    gfx::Shader ssaoBlurPass(sh + "post.vert",         sh + "ssao_blur.frag");
    gfx::Shader lightingPass(sh + "post.vert",         sh + "pipeline_lighting.frag");
    gfx::Shader bloomPass   (sh + "post.vert",         sh + "bloom_blur.frag");
    gfx::Shader compositePass(sh + "post.vert",        sh + "composite.frag");
    gfx::Shader emissivePass(sh + "flat.vert",         sh + "emissive_mrt.frag");
    gfx::Shader depthViewPass(sh + "post.vert",        sh + "depth_view.frag");
    if (!shadowPass.valid() || !geometryPass.valid() || !ssaoPass.valid()
        || !ssaoBlurPass.valid() || !lightingPass.valid() || !bloomPass.valid()
        || !compositePass.valid() || !emissivePass.valid() || !depthViewPass.valid()) {
        std::fprintf(stderr, "[L42] 着色器编译失败。\n");
        return 1;
    }

    // =========================================================================
    // 网格与贴图
    // =========================================================================
    gfx::Mesh cube(gfx::geometry::cube(1.0f), "L42.cube");
    gfx::Mesh sphere(gfx::geometry::sphere(0.5f, 32, 16), "L42.sphere");
    gfx::Mesh torus(gfx::geometry::torus(0.4f, 0.16f, 32, 16), "L42.torus");
    gfx::Mesh ground(gfx::geometry::plane(1.0f, 1.0f, 1, 1), "L42.ground");
    gfx::Mesh bulb(gfx::geometry::sphere(0.5f, 12, 8), "L42.bulb");
    gfx::Mesh fullscreen(gfx::geometry::quad(2.0f), "L42.fullscreenQuad");
    const gfx::Mesh* meshes[3] = {&cube, &sphere, &torus};

    gfx::TexturePtr albedoTex =
        gfx::Texture::loadFromFile("assets/models/cube/checker.png", true, true);
    if (!albedoTex) {
        std::fprintf(stderr, "[L42] 贴图加载失败。\n");
        return 1;
    }

    // =========================================================================
    // 阴影贴图：一张 2048² 的深度纹理
    // =========================================================================
    gfx::TexturePtr shadowMap =
        gfx::Texture::createEmpty2D(kShadowMapSize, kShadowMapSize,
                                   GL_DEPTH_COMPONENT32F, GL_DEPTH_COMPONENT, GL_FLOAT);
    forceNearest(shadowMap);
    gfx::Framebuffer shadowFbo(kShadowMapSize, kShadowMapSize);
    shadowFbo.bind();
    // 只挂深度、没有颜色附件。Framebuffer 内部会把绘制/读取缓冲设为 NONE
    // ——一个只写深度的 FBO 必须这么做，否则帧缓冲不完整。
    shadowFbo.attachDepthTexture(shadowMap);
    shadowFbo.unbind();
    shadowFbo.checkComplete("L42.shadowMap");

    // 太阳：uSunDir 是**指向光源**的方向（着色器里 dot(N, sunDir) 直接用）。
    const glm::vec3 sunDir   = glm::normalize(glm::vec3(-0.45f, 0.80f, 0.38f));
    const glm::vec3 sunColor = glm::vec3(1.0f, 0.96f, 0.88f) * 2.2f;

    // 正交范围必须包住整个要投影的场景。太大 → 每个纹素覆盖的世界面积变大、
    // 阴影变糊；太小 → 边界外的物体没有阴影。这里按场景尺寸（约 ±22）取值。
    constexpr float kSceneHalf = 24.0f;
    const glm::mat4 lightProj = glm::ortho(-kSceneHalf, kSceneHalf,
                                           -kSceneHalf, kSceneHalf, 1.0f, 90.0f);
    const glm::mat4 lightView = glm::lookAt(sunDir * 45.0f, glm::vec3(0.0f),
                                            glm::vec3(0.0f, 1.0f, 0.0f));
    const glm::mat4 lightSpaceMatrix = lightProj * lightView;

    // =========================================================================
    // 场景
    // =========================================================================
    std::vector<SceneObject> objects;
    auto addObject = [&](const glm::vec3& pos, const glm::vec3& scale, float rotY,
                         const glm::vec3& tint, float spec, int mesh) {
        SceneObject o;
        o.model = glm::translate(glm::mat4(1.0f), pos);
        if (rotY != 0.0f) o.model = glm::rotate(o.model, rotY, glm::vec3(0.0f, 1.0f, 0.0f));
        o.model = glm::scale(o.model, scale);
        o.normalMatrix = glm::transpose(glm::inverse(glm::mat3(o.model)));
        o.tint = tint;
        o.specular = spec;
        o.meshIndex = mesh;
        objects.push_back(o);
    };

    // 两面墙：既提供墙角（SSAO），也提供大块的投影面（阴影）。
    addObject({0.0f, 3.0f, -9.0f}, {20.0f, 6.0f, 0.5f}, 0.0f, {0.72f, 0.70f, 0.68f}, 0.15f, 0);
    addObject({-10.0f, 3.0f, 0.0f}, {0.5f, 6.0f, 18.0f}, 0.0f, {0.70f, 0.68f, 0.72f}, 0.15f, 0);

    for (int i = 0; i < 5; ++i) {
        const float x = -6.5f + static_cast<float>(i) * 3.3f;
        addObject({x, 1.8f, -7.5f}, {1.1f, 3.6f, 1.1f}, 0.0f, {0.85f, 0.55f, 0.35f}, 0.5f, 0);
    }
    addObject({4.0f, 1.0f, 1.0f}, {2.0f, 2.0f, 2.0f}, 0.3f, {0.45f, 0.65f, 0.85f}, 0.6f, 0);
    addObject({4.0f, 2.8f, 1.0f}, {1.4f, 1.4f, 1.4f}, 0.8f, {0.50f, 0.70f, 0.90f}, 0.6f, 0);
    addObject({4.0f, 4.0f, 1.0f}, {0.9f, 0.9f, 0.9f}, 1.4f, {0.55f, 0.75f, 0.95f}, 0.6f, 0);
    addObject({-3.5f, 1.0f, 2.5f}, {2.0f, 2.0f, 2.0f}, 0.0f, {0.85f, 0.85f, 0.80f}, 0.8f, 1);
    addObject({-6.5f, 0.7f, 5.0f}, {1.4f, 1.4f, 1.4f}, 0.0f, {0.80f, 0.40f, 0.40f}, 0.7f, 1);
    addObject({0.5f, 1.4f, 4.0f}, {2.4f, 2.4f, 2.4f}, 0.9f, {0.55f, 0.85f, 0.60f}, 0.7f, 2);
    addObject({7.0f, 1.2f, 4.5f}, {2.0f, 2.0f, 2.0f}, 2.1f, {0.90f, 0.80f, 0.45f}, 0.7f, 2);

    SceneObject floorObj;
    floorObj.model = glm::scale(glm::mat4(1.0f), glm::vec3(44.0f, 1.0f, 44.0f));
    floorObj.normalMatrix = glm::transpose(glm::inverse(glm::mat3(floorObj.model)));
    floorObj.tint     = glm::vec3(0.60f);
    floorObj.specular = 0.1f;

    // =========================================================================
    // 点光源
    // =========================================================================
    std::vector<Light> lights;
    std::vector<glm::vec3> lightBasePos;
    {
        const glm::vec3 colors[5] = {
            {1.0f, 0.72f, 0.40f}, {0.42f, 0.70f, 1.0f}, {1.0f, 0.38f, 0.34f},
            {0.55f, 1.0f, 0.62f}, {0.88f, 0.52f, 1.0f},
        };
        const glm::vec3 positions[5] = {
            {-4.5f, 2.2f, 3.5f}, {5.0f, 3.2f, 2.5f}, {-7.0f, 1.5f, -3.5f},
            {1.5f, 4.8f, -2.5f}, {7.5f, 2.5f, -4.5f},
        };
        for (int i = 0; i < 5; ++i) {
            const glm::vec3 col = colors[i] * (5.0f + static_cast<float>(i % 3) * 2.0f);
            Light L;
            L.posRadius = glm::vec4(positions[i], radiusForLight(col));
            L.color     = glm::vec4(col, 1.0f);
            lights.push_back(L);
            lightBasePos.push_back(positions[i]);
        }
    }

    GLuint lightSsbo = 0;
    glGenBuffers(1, &lightSsbo);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, lightSsbo);
    glBufferData(GL_SHADER_STORAGE_BUFFER,
                 static_cast<GLsizeiptr>(lights.size() * sizeof(Light)),
                 lights.data(), GL_DYNAMIC_DRAW);
    gfx::labelObject(GL_BUFFER, "L42.lightSSBO", lightSsbo);

    const std::vector<glm::vec3> ssaoKernel = makeSsaoKernel(kSsaoKernelSize);
    gfx::TexturePtr noiseTex = makeNoiseTexture();
    Offscreen os = createOffscreen(window.width(), window.height());

    // =========================================================================
    // 相机与交互状态
    // =========================================================================
    gfx::Camera camera(glm::vec3(2.0f, 6.0f, 16.0f), glm::vec3(0.0f, 1.0f, 0.0f),
                      -100.0f, -16.0f);
    camera.setMovementSpeed(9.0f);
    camera.setNearFar(0.3f, 130.0f);

    int   mode          = 0;      // 0=最终 1=阴影图 2=SSAO 3=亮部
    int   tonemap       = 1;
    float bloomStrength = 0.6f;
    float exposure      = 1.0f;
    float ssaoRadius    = 0.7f;
    float shadowBias    = 0.0035f;
    int   bloomRounds   = 3;
    bool  animate       = true;
    bool  stateLeak     = false;
    float animTime      = 0.0f;

    // 这两个矩阵每帧更新，pass 的 lambda 通过引用捕获它们。
    glm::mat4 view{1.0f};
    glm::mat4 proj{1.0f};
    size_t bloomResult = 0;

    window.setResizeCallback([&](int w, int h) {
        if (w <= 0 || h <= 0) return;
        os = createOffscreen(w, h);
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

    /// 提交场景几何。shadow pass 只需要位置，所以用 withMaterial 区分——
    /// 否则 shadow_depth.frag 里不存在的材质 uniform 会刷一堆警告。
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
        for (const SceneObject& o : objects) submit(o, *meshes[o.meshIndex]);
    };

    auto drawFullscreen = [&]() {
        glDisable(GL_DEPTH_TEST);
        fullscreen.draw();
        glEnable(GL_DEPTH_TEST);
    };

    // =========================================================================
    // 管线定义：7 个 pass 按执行顺序排列
    // =========================================================================
    enum PassId {
        kShadow = 0, kGBuffer, kSsao, kSsaoBlur, kLighting, kBloom, kComposite,
        kPassCount
    };

    std::vector<Pass> passes;
    passes.reserve(kPassCount);

    // ---- ① Shadow -----------------------------------------------------------
    passes.push_back(Pass{
        "Shadow", "场景几何", "shadowMap(2048² 深度)",
        "太阳不再投影；光照 pass 也会跳过阴影查询，画面整体变平",
        true,
        [&]() {
            gfx::pushDebugGroup("L42.shadow");
            shadowFbo.bind();
            // 阴影贴图的尺寸与屏幕无关，必须单独设 viewport。
            // 漏了这一行，只有左下角 1280×720 的区域被渲染，剩下的阴影
            // 图是空白——这就是本课要讲的状态泄漏的孪生兄弟。
            glViewport(0, 0, kShadowMapSize, kShadowMapSize);
            glClear(GL_DEPTH_BUFFER_BIT);
            // 正面剔除改成剔除正面（只画背面）能把自遮挡的偏差转移到
            // 物体内部，但仅适用于封闭的几何。本课场景里有地面这种单面
            // 片（背面一剔就消失），所以保持默认，靠斜面偏移解决失真。
            shadowPass.use();
            shadowPass.setMat4("uLightSpaceMatrix", lightSpaceMatrix);
            drawScene(shadowPass, /*withMaterial=*/false);
            shadowFbo.unbind();
            gfx::popDebugGroup();
        }});

    // ---- ② G-Buffer ---------------------------------------------------------
    passes.push_back(Pass{
        "G-Buffer", "场景几何 + albedo 贴图", "gPosition / gNormal / gAlbedoSpec",
        "下游全部 pass 读到的是上一帧的 G-Buffer，画面几何冻结（相机能动但看到的是旧帧）",
        true,
        [&]() {
            gfx::pushDebugGroup("L42.gbuffer");
            os.gbufferFbo->bind();
            glViewport(0, 0, os.width, os.height);
            glClearColor(0.0f, 0.0f, 0.0f, 0.0f);   // alpha=0 标记背景
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            geometryPass.use();
            geometryPass.setMat4("uView", view);
            geometryPass.setMat4("uProjection", proj);
            drawScene(geometryPass, /*withMaterial=*/true);
            os.gbufferFbo->unbind();
            gfx::popDebugGroup();
        }});

    // ---- ③ SSAO -------------------------------------------------------------
    passes.push_back(Pass{
        "SSAO", "gPosition / gNormal / 噪声纹理", "ssaoTex(R16F)",
        "环境光遮蔽冻结在上一帧；转动视角时暗部位置明显对不上",
        true,
        [&]() {
            gfx::pushDebugGroup("L42.ssao");
            os.ssaoFbo->bind();
            glViewport(0, 0, os.width, os.height);
            glClear(GL_COLOR_BUFFER_BIT);
            ssaoPass.use();
            ssaoPass.setInt("gPosition", 0);
            ssaoPass.setInt("gNormal", 1);
            ssaoPass.setInt("uNoiseTex", 2);
            os.gPosition->bind(0);
            os.gNormal->bind(1);
            noiseTex->bind(2);
            glUniform3fv(glGetUniformLocation(ssaoPass.id(), "uSamples"),
                         kSsaoKernelSize, &ssaoKernel[0].x);
            ssaoPass.setInt("uSampleCount", kSsaoKernelSize);
            ssaoPass.setFloat("uRadius", ssaoRadius);
            ssaoPass.setFloat("uBias", 0.025f);
            ssaoPass.setFloat("uStrength", 1.5f);
            ssaoPass.setVec2("uNoiseScale",
                             glm::vec2(static_cast<float>(os.width) / kNoiseDim,
                                       static_cast<float>(os.height) / kNoiseDim));
            ssaoPass.setMat4("uView", view);
            ssaoPass.setMat4("uProjection", proj);
            drawFullscreen();
            os.ssaoFbo->unbind();
            gfx::popDebugGroup();
        }});

    // ---- ④ SSAO Blur --------------------------------------------------------
    passes.push_back(Pass{
        "SSAO Blur", "ssaoTex", "ssaoBlurTex(R16F)",
        "光照 pass 直接采样未模糊的 SSAO，暗部带明显的 4×4 颗粒噪点",
        true,
        [&]() {
            gfx::pushDebugGroup("L42.ssao_blur");
            os.ssaoBlurFbo->bind();
            glViewport(0, 0, os.width, os.height);
            glClear(GL_COLOR_BUFFER_BIT);
            ssaoBlurPass.use();
            ssaoBlurPass.setInt("uSsaoTex", 0);
            os.ssaoTex->bind(0);
            drawFullscreen();
            os.ssaoBlurFbo->unbind();
            gfx::popDebugGroup();
        }});

    // ---- ⑤ Lighting ---------------------------------------------------------
    passes.push_back(Pass{
        "Lighting", "G-Buffer + ssaoBlurTex + shadowMap + 光源SSBO",
        "hdrScene / hdrBright（MRT）",
        "HDR 结果冻结；合成 pass 拿到的是上一帧的光照",
        true,
        [&]() {
            gfx::pushDebugGroup("L42.lighting");
            os.hdrFbo->bind();
            glViewport(0, 0, os.width, os.height);
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            lightingPass.use();
            lightingPass.setInt("gPosition", 0);
            lightingPass.setInt("gNormal", 1);
            lightingPass.setInt("gAlbedoSpec", 2);
            lightingPass.setInt("uSsaoTex", 3);
            lightingPass.setInt("uShadowMap", 4);
            os.gPosition->bind(0);
            os.gNormal->bind(1);
            os.gAlbedoSpec->bind(2);
            // 模糊 pass 被禁用时直接用未模糊的 SSAO，而不是读一张陈旧的
            // 模糊结果——这样关掉 F4 能直接看到噪点，而不是看到一帧滞后。
            if (passes[kSsaoBlur].enabled) {
                os.ssaoBlurTex->bind(3);
            } else {
                os.ssaoTex->bind(3);
            }
            shadowMap->bind(4);
            glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, lightSsbo);
            lightingPass.setInt("uLightCount", static_cast<int>(lights.size()));
            lightingPass.setVec3("uCamPos", camera.position());
            lightingPass.setFloat("uAmbient", 0.32f);
            lightingPass.setBool("uUseSsao", passes[kSsao].enabled);
            lightingPass.setBool("uUseShadow", passes[kShadow].enabled);
            lightingPass.setVec3("uSunDir", sunDir);
            lightingPass.setVec3("uSunColor", sunColor);
            lightingPass.setMat4("uLightSpaceMatrix", lightSpaceMatrix);
            lightingPass.setFloat("uShadowBias", shadowBias);
            lightingPass.setFloat("uBloomThreshold", 1.0f);
            lightingPass.setFloat("uBloomKnee", 0.6f);
            drawFullscreen();

            // 自发光灯泡：先把 G-Buffer 深度拷过来，才能被前景几何正确遮挡。
            glBindFramebuffer(GL_READ_FRAMEBUFFER, os.gbufferFbo->id());
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, os.hdrFbo->id());
            glBlitFramebuffer(0, 0, os.width, os.height, 0, 0, os.width, os.height,
                              GL_DEPTH_BUFFER_BIT, GL_NEAREST);
            os.hdrFbo->bind();
            emissivePass.use();
            emissivePass.setMat4("uView", view);
            emissivePass.setMat4("uProjection", proj);
            for (const Light& L : lights) {
                glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(L.posRadius));
                model = glm::scale(model, glm::vec3(0.34f));
                emissivePass.setMat4("uModel", model);
                emissivePass.setVec3("uEmissive", glm::vec3(L.color) * 0.35f);
                bulb.draw();
            }
            os.hdrFbo->unbind();
            gfx::popDebugGroup();
        }});

    // ---- ⑥ Bloom ------------------------------------------------------------
    passes.push_back(Pass{
        "Bloom", "hdrBright", "bloomTex（半分辨率 ping-pong）",
        "亮处没有光晕；顺便注意：它也不再改 viewport，于是 X 键的泄漏演示失效",
        true,
        [&]() {
            gfx::pushDebugGroup("L42.bloom");
            // 这一行是本课状态泄漏演示的源头：bloom 跑在半分辨率上，
            // viewport 被改小了。下一个 pass 如果不改回来，就只能画到屏幕
            // 左下四分之一。
            glViewport(0, 0, os.bloomWidth, os.bloomHeight);
            bloomPass.use();
            bloomPass.setInt("uSourceTex", 0);
            bool horizontal = true;
            bool firstIteration = true;
            const int totalPasses = bloomRounds * 2;
            for (int i = 0; i < totalPasses; ++i) {
                const size_t writeIdx = horizontal ? 0u : 1u;
                os.bloomFbo[writeIdx]->bind();
                bloomPass.setBool("uHorizontal", horizontal);
                if (firstIteration) {
                    os.hdrBright->bind(0);
                    firstIteration = false;
                } else {
                    os.bloomTex[1u - writeIdx]->bind(0);
                }
                drawFullscreen();
                os.bloomFbo[writeIdx]->unbind();
                horizontal = !horizontal;
            }
            bloomResult = horizontal ? 1u : 0u;
            gfx::popDebugGroup();
        }});

    // ---- ⑦ Composite --------------------------------------------------------
    passes.push_back(Pass{
        "Composite", "hdrScene + bloomTex（或调试通道）", "默认帧缓冲（屏幕）",
        "屏幕不再被写入，画面完全冻结（前面 6 个 pass 仍在跑，只是没人把结果送上屏）",
        true,
        [&]() {
            gfx::pushDebugGroup("L42.composite");
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            // 每个 pass 自己负责把它需要的状态设对，不假设上一个 pass 留下
            // 了什么——这是多 pass 管线唯一可靠的纪律。按 X 可以把这一行跳过，
            // 看看不遵守纪律会发生什么。
            if (!stateLeak) {
                glViewport(0, 0, window.width(), window.height());
            }
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

            if (mode == 1) {
                // 阴影贴图可视化：它是正交投影的线性深度，值挤在靠近 1.0 的
                // 一小段，不做对比度拉伸看上去几乎全白。
                depthViewPass.use();
                depthViewPass.setInt("uDepthMap", 0);
                shadowMap->bind(0);
                depthViewPass.setBool("uLinearize", false);
                depthViewPass.setFloat("uNear", 1.0f);
                depthViewPass.setFloat("uFar", 90.0f);
                depthViewPass.setFloat("uContrast", 2.5f);
                drawFullscreen();
                gfx::popDebugGroup();
                return;
            }

            compositePass.use();
            compositePass.setInt("uSceneTex", 0);
            compositePass.setInt("uBloomTex", 1);
            compositePass.setInt("uSsaoTex", 2);
            os.hdrScene->bind(0);
            // 模式 4（亮部图）绑未模糊的亮部，其余绑 bloom 结果。
            if (mode == 3) {
                os.hdrBright->bind(1);
            } else {
                os.bloomTex[bloomResult]->bind(1);
            }
            if (passes[kSsaoBlur].enabled) {
                os.ssaoBlurTex->bind(2);
            } else {
                os.ssaoTex->bind(2);
            }
            compositePass.setBool("uUseBloom", passes[kBloom].enabled);
            compositePass.setFloat("uBloomStrength", bloomStrength);
            compositePass.setFloat("uExposure", exposure);
            compositePass.setInt("uTonemap", tonemap);
            // composite.frag 的 uMode：0=正常，3=SSAO，4=亮部图。
            const int shaderMode = (mode == 2) ? 3 : (mode == 3) ? 4 : 0;
            compositePass.setInt("uMode", shaderMode);
            drawFullscreen();
            gfx::popDebugGroup();
        }});

    /// 打印管线拓扑。这个小功能就是 RenderGraph 的价值所在：把「谁读谁写」
    /// 写成数据而不是注释，就能随时倒出来校对。
    auto printTopology = [&]() {
        std::printf("\n[L42] ===== 管线拓扑（按执行顺序） =====\n");
        for (size_t i = 0; i < passes.size(); ++i) {
            const Pass& p = passes[i];
            std::printf("  F%zu %-10s [%s]\n", i + 1, p.name, p.enabled ? "开" : "关");
            std::printf("       读: %s\n", p.consumes);
            std::printf("       写: %s\n", p.produces);
        }
        std::printf("[L42] 任意两个 pass 之间只要「上游写的资源」出现在「下游读的资源」里，\n");
        std::printf("[L42] 它们的顺序就不能交换。这就是 RenderGraph 自动推导执行顺序的依据。\n\n");
    };

    window.setKeyCallback([&](int key, int, int action, int) {
        if (action != GLFW_PRESS) return;
        if (key == GLFW_KEY_ESCAPE) glfwSetWindowShouldClose(window.handle(), GLFW_TRUE);

        if (key >= GLFW_KEY_F1 && key <= GLFW_KEY_F7) {
            const size_t idx = static_cast<size_t>(key - GLFW_KEY_F1);
            Pass& p = passes[idx];
            p.enabled = !p.enabled;
            std::printf("[L42] pass 「%s」%s\n", p.name, p.enabled ? "已开启" : "已关闭");
            if (!p.enabled) std::printf("       后果：%s\n", p.ifDisabled);
        }
        if (key == GLFW_KEY_G) printTopology();
        if (key == GLFW_KEY_X) {
            stateLeak = !stateLeak;
            if (stateLeak) {
                std::printf("[L42] 已开启状态泄漏演示：合成 pass 不再重置 viewport。\n");
                std::printf("       画面应该只占左下四分之一——因为 bloom pass 把 viewport\n");
                std::printf("       改成了半分辨率，而合成 pass 直接继承了它。\n");
                std::printf("       症状在合成 pass，病根在 bloom pass——这就是多 pass 管线\n");
                std::printf("       最难查的一类 bug。\n");
            } else {
                std::printf("[L42] 已关闭状态泄漏演示。\n");
            }
        }
        if (key >= GLFW_KEY_1 && key <= GLFW_KEY_4) {
            mode = key - GLFW_KEY_1;
            const char* names[4] = {"最终画面", "阴影贴图", "SSAO", "亮部图"};
            std::printf("[L42] 显示: %s\n", names[mode]);
        }
        if (key == GLFW_KEY_T) {
            tonemap = 1 - tonemap;
            std::printf("[L42] 色调映射: %s\n", tonemap == 1 ? "ACES" : "Reinhard");
        }
        if (key == GLFW_KEY_COMMA) {
            bloomStrength = std::max(0.0f, bloomStrength - 0.05f);
            std::printf("[L42] Bloom 强度: %.2f\n", bloomStrength);
        }
        if (key == GLFW_KEY_PERIOD) {
            bloomStrength = std::min(3.0f, bloomStrength + 0.05f);
            std::printf("[L42] Bloom 强度: %.2f\n", bloomStrength);
        }
        if (key == GLFW_KEY_MINUS || key == GLFW_KEY_KP_SUBTRACT) {
            exposure = std::max(0.1f, exposure - 0.1f);
            std::printf("[L42] 曝光: %.2f\n", exposure);
        }
        if (key == GLFW_KEY_EQUAL || key == GLFW_KEY_KP_ADD) {
            exposure = std::min(5.0f, exposure + 0.1f);
            std::printf("[L42] 曝光: %.2f\n", exposure);
        }
        if (key == GLFW_KEY_SPACE) {
            animate = !animate;
            std::printf("[L42] 光源动画: %s\n", animate ? "开" : "暂停");
        }
        if (key == GLFW_KEY_R) {
            shadowPass.tryHotReload();
            geometryPass.tryHotReload();
            ssaoPass.tryHotReload();
            ssaoBlurPass.tryHotReload();
            lightingPass.tryHotReload();
            bloomPass.tryHotReload();
            compositePass.tryHotReload();
            emissivePass.tryHotReload();
            depthViewPass.tryHotReload();
            std::printf("[L42] 着色器已尝试热重载。\n");
        }
    });

    double avgFrameMs = 0.0;
    int frameIndex = 0;

    window.setFrameCallback([&](float dt) {
        gfx::Camera::Movement m = gfx::Camera::Movement::None;
        if (window.isKeyDown(GLFW_KEY_W)) m |= gfx::Camera::Movement::Forward;
        if (window.isKeyDown(GLFW_KEY_S)) m |= gfx::Camera::Movement::Back;
        if (window.isKeyDown(GLFW_KEY_A)) m |= gfx::Camera::Movement::Left;
        if (window.isKeyDown(GLFW_KEY_D)) m |= gfx::Camera::Movement::Right;
        if (window.isKeyDown(GLFW_KEY_Q)) m |= gfx::Camera::Movement::Down;
        if (window.isKeyDown(GLFW_KEY_E)) m |= gfx::Camera::Movement::Up;
        camera.processKeyboard(m, dt);

        view = camera.viewMatrix();
        proj = camera.projectionMatrix(window.aspect());

        if (animate) {
            animTime += dt;
            for (size_t i = 0; i < lights.size(); ++i) {
                glm::vec3 p = lightBasePos[i];
                const float ph = static_cast<float>(i) * 1.7f;
                p.x += std::sin(animTime * 0.55f + ph) * 2.6f;
                p.z += std::cos(animTime * 0.42f + ph) * 2.2f;
                lights[i].posRadius = glm::vec4(p, lights[i].posRadius.w);
            }
            glBindBuffer(GL_SHADER_STORAGE_BUFFER, lightSsbo);
            glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0,
                            static_cast<GLsizeiptr>(lights.size() * sizeof(Light)),
                            lights.data());
        }

        // =====================================================================
        // 整帧就是这三行：按顺序跑完所有启用的 pass。
        //
        // 把一帧拆成「数据（pass 列表）+ 驱动循环」之后，很多事情变得很便宜：
        // 单个 pass 可开关、可重排、可逐个计时（L43 就在这个循环里插入 GPU
        // 计时查询）。如果把七个 pass 直接展开写在这里，这些能力一个都没有。
        // =====================================================================
        for (Pass& p : passes) {
            if (p.enabled) p.run();
        }

        const double frameMs = dt * 1000.0;
        avgFrameMs = (frameIndex == 0) ? frameMs : avgFrameMs * 0.94 + frameMs * 0.06;

        if (++frameIndex % 30 == 0) {
            // 标题栏直接把 pass 开关状态画成七个格子，一眼能看出当前跑了几个 pass。
            char flags[16] = {0};
            for (size_t i = 0; i < passes.size() && i < 7; ++i) {
                flags[i] = passes[i].enabled ? '#' : '.';
            }
            char title[300];
            std::snprintf(title, sizeof(title),
                          "L42 — Multi-pass Pipeline | pass[%s] | %s | %s | %s"
                          " | %.2f ms | %.0f FPS",
                          flags,
                          mode == 0 ? "最终画面" : mode == 1 ? "阴影贴图"
                                    : mode == 2 ? "SSAO" : "亮部图",
                          tonemap == 1 ? "ACES" : "Reinhard",
                          stateLeak ? "状态泄漏演示中" : "状态正常",
                          avgFrameMs, avgFrameMs > 0.0 ? 1000.0 / avgFrameMs : 0.0);
            glfwSetWindowTitle(window.handle(), title);
        }
    });

    printTopology();
    std::printf("[L42] 按 F1~F7 逐个关掉 pass，看画面如何降级——这比读任何依赖图都直观。\n");
    std::printf("[L42] 按 X 复现经典的 viewport 状态泄漏事故。\n");
    window.run();

    glDeleteBuffers(1, &lightSsbo);
    return 0;
}
