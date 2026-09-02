// =============================================================================
// L41 — Screen Space Effects（屏幕空间效果：SSAO + Bloom）
// =============================================================================
//
// ## 学习目标
//   1. 理解「屏幕空间技术」这一整类方法的共同套路与共同软肋
//   2. 实现 SSAO：半球核采样 + 噪声旋转 + 匹配周期的模糊
//   3. 实现 Bloom：MRT 提亮部 + 半分辨率 ping-pong 分离高斯 + HDR 相加
//   4. 建立「线性空间做计算、最后一步才 tonemap + gamma」的管线纪律
//
// ## 原理
// L39 把渲染拆成了「几何 → G-Buffer → 光照」。一旦有了 G-Buffer，屏幕上
// 每个像素的位置、法线、颜色就都能随机访问了——这打开了一整类新玩法：
// 不再需要遍历场景几何，只在 2D 图像上采样邻域，就能近似出很多本来要靠
// 光线追踪才能算的效果。
//
// 本课的两个效果代表了屏幕空间技术的两种典型形态：
//   - **SSAO**：读 G-Buffer 的几何信息，在邻域内做**空间**统计（遮蔽率）
//   - **Bloom**：读光照结果，在邻域内做**能量**扩散（卷积模糊）
// SSR（屏幕空间反射）、SSGI、TAA、景深、运动模糊全都是这个套路的变体。
//
// 完整管线（6 个 pass）：
//   ① 几何 pass       → G-Buffer（位置/法线/颜色，复用 L39 的着色器）
//   ② SSAO pass       → 遮蔽因子（R16F 单通道）
//   ③ SSAO 模糊       → 抹掉噪声颗粒
//   ④ 光照 pass       → MRT 双输出：HDR 场景色 + 亮部图
//      └ 自发光灯泡以前向方式补画（需要先把 G-Buffer 深度拷过来）
//   ⑤ Bloom 模糊      → 半分辨率 ping-pong，横竖各一趟为一轮
//   ⑥ 合成 pass       → 相加 → 曝光 → 色调映射 → gamma → 屏幕
//
// ## 屏幕空间技术的共同软肋
// 它们只能看见**屏幕上有的东西**。屏幕外的、被挡住的几何一概不存在：
//   - 视野外的墙不会在画面边缘投下遮蔽 → 转动视角时暗部会「呼吸」
//   - 被前景挡住的物体不会遮蔽后面 → 遮挡关系有时对不上
//   - 分辨率一降，效果精度跟着降（半分辨率 SSAO 的边缘会闪）
// 这不是实现 bug，是方法本身的边界。知道边界在哪，才知道什么时候该换
// 方法（体素 AO、光线追踪 AO）。
//
// ## 常见陷阱
//   1. **SSAO 忘了转视图空间**：G-Buffer 存的是世界坐标，但把采样点投影
//      回屏幕必须用视图空间坐标 + 投影矩阵。直接拿世界坐标乘投影矩阵，
//      画面上会出现完全随机的暗块。
//   2. **噪声纹理不是 GL_REPEAT**：createEmpty2D 默认 CLAMP_TO_EDGE，
//      整屏共用同一个采样图案，明显的条带纹路。
//   3. **AO 乘到直接光上**：AO 只属于环境/间接光。乘到直接光上，高光被
//      压黑、光源移动时暗部不跟着变，物理上直接错。
//   4. **在 tonemap 之后提亮部或加 bloom**：HDR 信息已经被压掉，光晕会
//      糊成一片纯白色块。整条管线必须留在线性空间，直到最后一个 pass。
//   5. **自发光物体只写了 MRT 的 location 0**：帧缓冲挂了两个附件时，
//      片元着色器必须两个都写，否则亮部图里那些像素是未定义值。
//   6. **窗口缩放后没重建全套离屏纹理**：本课有 7 张离屏纹理、5 个 FBO，
//      漏掉任何一个都会导致采样错位或帧缓冲不完整。
//
// ## 操作方式
//   1 / 2 / 3 / 4 / 5   最终画面 / SSAO 原始 / SSAO 模糊后 / 亮部图 / bloom 模糊结果
//   O                   开关 SSAO（看它对暗部的贡献）
//   B                   开关 Bloom
//   T                   切换色调映射曲线（Reinhard / ACES）
//   [ / ]               SSAO 采样半径 -/+
//   , / .               Bloom 强度 -/+
//   - / =               曝光 -/+
//   N                   Bloom 模糊轮数循环（1/2/3/5/8）
//   空格                 暂停光源动画
//   R                   热重载着色器
//   WASD + 鼠标         移动视角，滚轮缩放
//   ESC                 退出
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
#include <memory>
#include <random>
#include <vector>

namespace {

constexpr int kSsaoKernelSize = 64;   // 与 ssao.frag 的 kMaxSamples 一致
constexpr int kNoiseDim       = 4;    // 4×4 噪声，模糊核也必须是 4×4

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

/// 与 L39 相同的半径反解，但本课光源强度远大于 1（为了产生泛光），
/// 反解出的半径会大到几百个单位——比整个场景都大，等于没有剔除。
/// 所以夹一个上限：这是「物理正确」与「性能可控」之间的常规折中。
float radiusForLight(const glm::vec3& color) {
    const float lightMax = std::max({color.r, color.g, color.b});
    const float disc = kAttLinear * kAttLinear
                     - 4.0f * kAttQuadratic * (1.0f - lightMax * 256.0f / 5.0f);
    if (disc <= 0.0f) return 1.0f;
    const float r = (-kAttLinear + std::sqrt(disc)) / (2.0f * kAttQuadratic);
    return std::min(r, 45.0f);
}

const char* modeName(int mode) {
    switch (mode) {
        case 0:  return "最终画面";
        case 1:  return "SSAO 原始";
        case 2:  return "SSAO 模糊后";
        case 3:  return "亮部图";
        default: return "bloom 模糊结果";
    }
}

void forceNearest(const gfx::TexturePtr& tex) {
    glBindTexture(GL_TEXTURE_2D, tex->id());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, 0);
}

// =============================================================================
// 离屏资源
// =============================================================================

/// G-Buffer：与 L39 完全一致的三张图。
struct GBuffer {
    std::unique_ptr<gfx::Framebuffer> fbo;
    gfx::TexturePtr position, normal, albedoSpec;
};

/// HDR 光照结果：两个颜色附件（场景色 + 亮部）+ 深度。
///
/// 深度附件是给自发光灯泡用的：光照 pass 是全屏 quad，本身不需要深度，
/// 但之后要在这张图上前向绘制灯泡，就必须有一份与 G-Buffer 一致的深度。
struct HdrTarget {
    std::unique_ptr<gfx::Framebuffer> fbo;
    gfx::TexturePtr scene, bright;
};

/// 单通道目标，SSAO 与它的模糊结果各一份。
struct SingleChannelTarget {
    std::unique_ptr<gfx::Framebuffer> fbo;
    gfx::TexturePtr tex;
};

/// 完整的一套离屏资源。窗口尺寸变化时整套重建。
struct Offscreen {
    GBuffer gbuffer;
    HdrTarget hdr;
    SingleChannelTarget ssao;
    SingleChannelTarget ssaoBlur;
    // Bloom 的 ping-pong 对。跑在半分辨率上：省一半带宽，而且同样的
    // 5-tap 核在屏幕上覆盖范围翻倍，光晕更宽。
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

    // ---- G-Buffer ----------------------------------------------------------
    os.gbuffer.position   = gfx::Texture::createEmpty2D(width, height, GL_RGBA16F,
                                                       GL_RGBA, GL_FLOAT);
    os.gbuffer.normal     = gfx::Texture::createEmpty2D(width, height, GL_RGBA16F,
                                                       GL_RGBA, GL_FLOAT);
    os.gbuffer.albedoSpec = gfx::Texture::createEmpty2D(width, height, GL_RGBA8,
                                                       GL_RGBA, GL_UNSIGNED_BYTE);
    // G-Buffer 必须 NEAREST：插值出来的「平均位置/平均法线」没有物理意义。
    forceNearest(os.gbuffer.position);
    forceNearest(os.gbuffer.normal);
    forceNearest(os.gbuffer.albedoSpec);

    os.gbuffer.fbo = std::make_unique<gfx::Framebuffer>(width, height);
    os.gbuffer.fbo->bind();
    os.gbuffer.fbo->attachColor(os.gbuffer.position);     // location 0
    os.gbuffer.fbo->attachColor(os.gbuffer.normal);       // location 1
    os.gbuffer.fbo->attachColor(os.gbuffer.albedoSpec);   // location 2
    os.gbuffer.fbo->attachDepthStencil();
    os.gbuffer.fbo->unbind();
    os.gbuffer.fbo->checkComplete("L41.gbuffer");

    // ---- SSAO 与它的模糊结果 -------------------------------------------------
    // 单通道 R16F 就够：遮蔽因子只是一个标量。用 RGBA16F 存会白白浪费
    // 四分之三的带宽——屏幕空间效果的性能几乎全部取决于带宽。
    os.ssao.tex = gfx::Texture::createEmpty2D(width, height, GL_R16F, GL_RED, GL_FLOAT);
    forceNearest(os.ssao.tex);
    os.ssao.fbo = std::make_unique<gfx::Framebuffer>(width, height);
    os.ssao.fbo->bind();
    os.ssao.fbo->attachColor(os.ssao.tex);
    os.ssao.fbo->unbind();
    os.ssao.fbo->checkComplete("L41.ssao");

    os.ssaoBlur.tex = gfx::Texture::createEmpty2D(width, height, GL_R16F, GL_RED, GL_FLOAT);
    forceNearest(os.ssaoBlur.tex);
    os.ssaoBlur.fbo = std::make_unique<gfx::Framebuffer>(width, height);
    os.ssaoBlur.fbo->bind();
    os.ssaoBlur.fbo->attachColor(os.ssaoBlur.tex);
    os.ssaoBlur.fbo->unbind();
    os.ssaoBlur.fbo->checkComplete("L41.ssaoBlur");

    // ---- HDR 光照结果（MRT 双输出）------------------------------------------
    // 必须是浮点格式。用 RGBA8 的话超过 1.0 的亮度会被硬件直接截断，
    // 「亮部」这个概念就不存在了，bloom 无从提取。
    os.hdr.scene  = gfx::Texture::createEmpty2D(width, height, GL_RGBA16F,
                                               GL_RGBA, GL_FLOAT);
    os.hdr.bright = gfx::Texture::createEmpty2D(width, height, GL_RGBA16F,
                                               GL_RGBA, GL_FLOAT);
    // 这两张要被后续 pass 采样，保持默认的 LINEAR：bloom 链降采样时
    // 硬件线性过滤能顺手帮忙做一次平均。
    os.hdr.fbo = std::make_unique<gfx::Framebuffer>(width, height);
    os.hdr.fbo->bind();
    os.hdr.fbo->attachColor(os.hdr.scene);    // location 0
    os.hdr.fbo->attachColor(os.hdr.bright);   // location 1
    os.hdr.fbo->attachDepthStencil();         // 给前向绘制的自发光灯泡用
    os.hdr.fbo->unbind();
    os.hdr.fbo->checkComplete("L41.hdr");

    // ---- Bloom ping-pong（半分辨率）-----------------------------------------
    for (int i = 0; i < 2; ++i) {
        os.bloomTex[static_cast<size_t>(i)] =
            gfx::Texture::createEmpty2D(os.bloomWidth, os.bloomHeight, GL_RGBA16F,
                                       GL_RGBA, GL_FLOAT);
        auto fbo = std::make_unique<gfx::Framebuffer>(os.bloomWidth, os.bloomHeight);
        fbo->bind();
        fbo->attachColor(os.bloomTex[static_cast<size_t>(i)]);
        fbo->unbind();
        fbo->checkComplete(i == 0 ? "L41.bloom0" : "L41.bloom1");
        os.bloomFbo[static_cast<size_t>(i)] = std::move(fbo);
    }

    const double gbMb = static_cast<double>(width) * height * (8 + 8 + 4)
                      / (1024.0 * 1024.0);
    const double hdrMb = static_cast<double>(width) * height * 8 * 2
                       / (1024.0 * 1024.0);
    const double aoMb = static_cast<double>(width) * height * 2 * 2
                      / (1024.0 * 1024.0);
    const double bloomMb = static_cast<double>(os.bloomWidth) * os.bloomHeight * 8 * 2
                         / (1024.0 * 1024.0);
    std::printf("[L41] 离屏资源重建 %d×%d：G-Buffer %.1f MB + HDR %.1f MB"
                " + AO %.1f MB + Bloom %.1f MB = 共 %.1f MB\n",
                width, height, gbMb, hdrMb, aoMb, bloomMb,
                gbMb + hdrMb + aoMb + bloomMb);
    return os;
}

// =============================================================================
// SSAO 的采样核与噪声
// =============================================================================

/// 生成落在 +Z 半球内的采样核。
///
/// 两个细节决定效果好坏：
///   1. 方向要覆盖整个半球（z 取 [0,1]，xy 取 [-1,1]，归一化后随机缩放）
///   2. 长度要**向原点聚集**。用 lerp(0.1, 1.0, t²) 让采样点密集在近处：
///      环境光遮蔽主要由紧邻的几何贡献，把采样预算花在远处是浪费。
///      少了这一步，墙角那条关键的暗线会明显偏淡。
std::vector<glm::vec3> makeSsaoKernel(int count) {
    std::mt19937 rng(41041);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    std::vector<glm::vec3> kernel;
    kernel.reserve(static_cast<size_t>(count));

    for (int i = 0; i < count; ++i) {
        glm::vec3 s(unit(rng) * 2.0f - 1.0f,
                    unit(rng) * 2.0f - 1.0f,
                    unit(rng));            // z ≥ 0：只要半球，不要整个球
        s = glm::normalize(s);
        s *= unit(rng);                    // 长度随机分布在半球内部

        float scale = static_cast<float>(i) / static_cast<float>(count);
        scale = 0.1f + (1.0f - 0.1f) * scale * scale;   // 向原点聚集
        kernel.push_back(s * scale);
    }
    return kernel;
}

/// 4×4 的随机切向量。z 必须为 0：着色器里要用 Gram-Schmidt 把它投影到
/// 法线的切平面上，若 z 不为 0 且方向恰好接近法线，减去法线分量后会得到
/// 一个接近零的向量，normalize 出 NaN，画面出现散落的黑点。
gfx::TexturePtr makeNoiseTexture() {
    std::mt19937 rng(909041);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);

    std::vector<glm::vec3> noise;
    noise.reserve(static_cast<size_t>(kNoiseDim * kNoiseDim));
    for (int i = 0; i < kNoiseDim * kNoiseDim; ++i) {
        noise.emplace_back(unit(rng) * 2.0f - 1.0f, unit(rng) * 2.0f - 1.0f, 0.0f);
    }

    auto tex = gfx::Texture::createEmpty2D(kNoiseDim, kNoiseDim, GL_RGBA16F,
                                          GL_RGB, GL_FLOAT);
    glBindTexture(GL_TEXTURE_2D, tex->id());
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, kNoiseDim, kNoiseDim,
                    GL_RGB, GL_FLOAT, noise.data());
    // 这两行是本课最容易漏的一步：噪声要在屏幕上平铺，环绕方式必须是
    // GL_REPEAT。createEmpty2D 给的默认是 CLAMP_TO_EDGE（对渲染目标才
    // 合适），照默认用下去整屏只有左下 4×4 个像素有随机性。
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, 0);
    gfx::labelObject(GL_TEXTURE, "L41.ssaoNoise", tex->id());
    return tex;
}

}  // namespace

int main() {
    gfx::Window::Config cfg;
    cfg.title  = "L41 — Screen Space Effects";
    cfg.width  = 1280;
    cfg.height = 720;
    gfx::Window window(cfg);

    gfx::enableDebugOutput();

    // =========================================================================
    // 着色器
    // =========================================================================
    const std::string sh = "assets/shaders/";
    gfx::Shader geometryPass(sh + "gbuffer.vert",   sh + "gbuffer.frag");
    gfx::Shader ssaoPass    (sh + "post.vert",      sh + "ssao.frag");
    gfx::Shader ssaoBlurPass(sh + "post.vert",      sh + "ssao_blur.frag");
    gfx::Shader lightingPass(sh + "post.vert",      sh + "ssao_lighting.frag");
    gfx::Shader bloomPass   (sh + "post.vert",      sh + "bloom_blur.frag");
    gfx::Shader compositePass(sh + "post.vert",     sh + "composite.frag");
    gfx::Shader emissivePass(sh + "flat.vert",      sh + "emissive_mrt.frag");
    if (!geometryPass.valid() || !ssaoPass.valid() || !ssaoBlurPass.valid()
        || !lightingPass.valid() || !bloomPass.valid() || !compositePass.valid()
        || !emissivePass.valid()) {
        std::fprintf(stderr, "[L41] 着色器编译失败。\n");
        return 1;
    }

    // =========================================================================
    // 网格与贴图
    // =========================================================================
    gfx::Mesh cube(gfx::geometry::cube(1.0f), "L41.cube");
    gfx::Mesh sphere(gfx::geometry::sphere(0.5f, 32, 16), "L41.sphere");
    gfx::Mesh torus(gfx::geometry::torus(0.4f, 0.16f, 32, 16), "L41.torus");
    gfx::Mesh ground(gfx::geometry::plane(1.0f, 1.0f, 1, 1), "L41.ground");
    gfx::Mesh bulb(gfx::geometry::sphere(0.5f, 12, 8), "L41.bulb");
    gfx::Mesh fullscreen(gfx::geometry::quad(2.0f), "L41.fullscreenQuad");
    const gfx::Mesh* meshes[3] = {&cube, &sphere, &torus};

    gfx::TexturePtr albedoTex =
        gfx::Texture::loadFromFile("assets/models/cube/checker.png", true, true);
    if (!albedoTex) {
        std::fprintf(stderr, "[L41] 贴图加载失败。\n");
        return 1;
    }

    // =========================================================================
    // 场景：刻意造出很多「墙角」和「接触面」，SSAO 才有东西可算
    // =========================================================================
    std::vector<SceneObject> objects;

    auto addObject = [&](const glm::vec3& pos, const glm::vec3& scale,
                         float rotY, const glm::vec3& tint, float spec, int mesh) {
        SceneObject o;
        o.model = glm::translate(glm::mat4(1.0f), pos);
        if (rotY != 0.0f) {
            o.model = glm::rotate(o.model, rotY, glm::vec3(0.0f, 1.0f, 0.0f));
        }
        o.model = glm::scale(o.model, scale);
        o.normalMatrix = glm::transpose(glm::inverse(glm::mat3(o.model)));
        o.tint = tint;
        o.specular = spec;
        o.meshIndex = mesh;
        objects.push_back(o);
    };

    // 两面互相垂直的墙 —— 交线处是观察 SSAO 的最佳位置。
    addObject({0.0f, 3.0f, -8.0f}, {18.0f, 6.0f, 0.4f}, 0.0f, {0.72f, 0.70f, 0.68f}, 0.15f, 0);
    addObject({-9.0f, 3.0f, 0.0f}, {0.4f, 6.0f, 16.0f}, 0.0f, {0.70f, 0.68f, 0.72f}, 0.15f, 0);

    // 一排贴着地面和墙面的柱子：底部与地面的接触线、与墙的夹角都会变暗。
    for (int i = 0; i < 5; ++i) {
        const float x = -6.0f + static_cast<float>(i) * 3.2f;
        addObject({x, 1.6f, -7.0f}, {1.1f, 3.2f, 1.1f}, 0.0f,
                  {0.85f, 0.55f, 0.35f}, 0.5f, 0);
    }

    // 堆叠的方块：块与块之间的缝隙是 SSAO 最擅长表现的细节。
    addObject({3.5f, 0.9f, 1.0f}, {1.8f, 1.8f, 1.8f}, 0.3f, {0.45f, 0.65f, 0.85f}, 0.6f, 0);
    addObject({3.5f, 2.5f, 1.0f}, {1.3f, 1.3f, 1.3f}, 0.8f, {0.50f, 0.70f, 0.90f}, 0.6f, 0);
    addObject({3.5f, 3.6f, 1.0f}, {0.9f, 0.9f, 0.9f}, 1.4f, {0.55f, 0.75f, 0.95f}, 0.6f, 0);

    // 落在地面上的球和环：球与地面只有一个切点，AO 应该在切点周围形成
    // 一小圈渐变的暗影——这是判断 SSAO 半径调得合不合适的最佳参照物。
    addObject({-3.0f, 0.9f, 2.5f}, {1.8f, 1.8f, 1.8f}, 0.0f, {0.85f, 0.85f, 0.80f}, 0.8f, 1);
    addObject({-5.5f, 0.6f, 4.5f}, {1.2f, 1.2f, 1.2f}, 0.0f, {0.80f, 0.40f, 0.40f}, 0.7f, 1);
    addObject({0.5f, 1.2f, 3.5f}, {2.2f, 2.2f, 2.2f}, 0.9f, {0.55f, 0.85f, 0.60f}, 0.7f, 2);
    addObject({6.5f, 1.0f, 4.0f}, {1.8f, 1.8f, 1.8f}, 2.1f, {0.90f, 0.80f, 0.45f}, 0.7f, 2);

    SceneObject floorObj;
    floorObj.model = glm::scale(glm::mat4(1.0f), glm::vec3(40.0f, 1.0f, 40.0f));
    floorObj.normalMatrix = glm::transpose(glm::inverse(glm::mat3(floorObj.model)));
    floorObj.tint     = glm::vec3(0.62f);
    floorObj.specular = 0.1f;

    // =========================================================================
    // 光源：强度远大于 1，这样才有超出显示范围的亮部可供泛光
    // =========================================================================
    std::vector<Light> lights;
    std::vector<glm::vec3> lightBasePos;
    {
        const glm::vec3 colors[6] = {
            {1.0f, 0.75f, 0.45f}, {0.45f, 0.70f, 1.0f}, {1.0f, 0.40f, 0.35f},
            {0.55f, 1.0f, 0.60f}, {1.0f, 0.95f, 0.85f}, {0.85f, 0.50f, 1.0f},
        };
        const glm::vec3 positions[6] = {
            {-4.0f, 2.2f, 3.0f}, { 4.5f, 3.0f, 2.0f}, {-6.5f, 1.4f, -3.0f},
            { 1.0f, 4.5f, -2.0f}, { 7.0f, 2.4f, -4.0f}, {-1.5f, 1.2f, 5.0f},
        };
        for (int i = 0; i < 6; ++i) {
            // 强度 6~10：Blinn-Phong 结果会明显超过 1.0，亮部图才有内容。
            const float intensity = 6.0f + static_cast<float>(i % 3) * 2.0f;
            const glm::vec3 col = colors[i] * intensity;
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
    gfx::labelObject(GL_BUFFER, "L41.lightSSBO", lightSsbo);

    // =========================================================================
    // SSAO 资源与离屏目标
    // =========================================================================
    const std::vector<glm::vec3> ssaoKernel = makeSsaoKernel(kSsaoKernelSize);
    gfx::TexturePtr noiseTex = makeNoiseTexture();

    Offscreen os = createOffscreen(window.width(), window.height());

    // =========================================================================
    // 相机与交互状态
    // =========================================================================
    gfx::Camera camera(glm::vec3(0.0f, 5.0f, 14.0f), glm::vec3(0.0f, 1.0f, 0.0f),
                      -90.0f, -14.0f);
    camera.setMovementSpeed(8.0f);
    // 近平面别设太小：SSAO 完全建立在深度/位置的精度上，近平面越小，
    // 远处的深度精度损失越大，遮蔽结果会变噪。
    camera.setNearFar(0.3f, 120.0f);

    int   mode        = 0;
    bool  useSsao     = true;
    bool  useBloom    = true;
    int   tonemap     = 1;        // 默认 ACES
    float ssaoRadius  = 0.7f;
    float ssaoBias    = 0.025f;
    float ssaoStrength = 1.6f;
    float bloomStrength = 0.65f;
    float exposure    = 1.0f;
    int   bloomRounds = 3;        // 一轮 = 横 + 竖两趟
    bool  animate     = true;
    float animTime    = 0.0f;

    const int kBloomRoundOptions[5] = {1, 2, 3, 5, 8};
    int bloomRoundIndex = 2;

    window.setResizeCallback([&](int w, int h) {
        if (w <= 0 || h <= 0) return;
        // 7 张纹理 + 5 个 FBO 整套重建。少重建一个就会采样错位。
        os = createOffscreen(w, h);
    });

    window.setKeyCallback([&](int key, int, int action, int) {
        if (action != GLFW_PRESS) return;
        if (key == GLFW_KEY_ESCAPE) glfwSetWindowShouldClose(window.handle(), GLFW_TRUE);
        if (key >= GLFW_KEY_1 && key <= GLFW_KEY_5) {
            mode = key - GLFW_KEY_1;
            std::printf("[L41] 显示: %s\n", modeName(mode));
        }
        if (key == GLFW_KEY_O) {
            useSsao = !useSsao;
            std::printf("[L41] SSAO: %s\n", useSsao ? "开" : "关");
        }
        if (key == GLFW_KEY_B) {
            useBloom = !useBloom;
            std::printf("[L41] Bloom: %s\n", useBloom ? "开" : "关");
        }
        if (key == GLFW_KEY_T) {
            tonemap = 1 - tonemap;
            std::printf("[L41] 色调映射: %s\n", tonemap == 1 ? "ACES" : "Reinhard");
        }
        if (key == GLFW_KEY_LEFT_BRACKET) {
            ssaoRadius = std::max(0.1f, ssaoRadius - 0.1f);
            std::printf("[L41] SSAO 半径: %.2f\n", ssaoRadius);
        }
        if (key == GLFW_KEY_RIGHT_BRACKET) {
            ssaoRadius = std::min(4.0f, ssaoRadius + 0.1f);
            std::printf("[L41] SSAO 半径: %.2f（过大 → 遮蔽渗到无关的远处几何上）\n",
                        ssaoRadius);
        }
        if (key == GLFW_KEY_COMMA) {
            bloomStrength = std::max(0.0f, bloomStrength - 0.05f);
            std::printf("[L41] Bloom 强度: %.2f\n", bloomStrength);
        }
        if (key == GLFW_KEY_PERIOD) {
            bloomStrength = std::min(3.0f, bloomStrength + 0.05f);
            std::printf("[L41] Bloom 强度: %.2f\n", bloomStrength);
        }
        if (key == GLFW_KEY_MINUS || key == GLFW_KEY_KP_SUBTRACT) {
            exposure = std::max(0.1f, exposure - 0.1f);
            std::printf("[L41] 曝光: %.2f\n", exposure);
        }
        if (key == GLFW_KEY_EQUAL || key == GLFW_KEY_KP_ADD) {
            exposure = std::min(5.0f, exposure + 0.1f);
            std::printf("[L41] 曝光: %.2f\n", exposure);
        }
        if (key == GLFW_KEY_N) {
            bloomRoundIndex = (bloomRoundIndex + 1) % 5;
            bloomRounds = kBloomRoundOptions[bloomRoundIndex];
            std::printf("[L41] Bloom 轮数: %d（共 %d 趟模糊）\n",
                        bloomRounds, bloomRounds * 2);
        }
        if (key == GLFW_KEY_SPACE) {
            animate = !animate;
            std::printf("[L41] 光源动画: %s\n", animate ? "开" : "暂停");
        }
        if (key == GLFW_KEY_R) {
            geometryPass.tryHotReload();
            ssaoPass.tryHotReload();
            ssaoBlurPass.tryHotReload();
            lightingPass.tryHotReload();
            bloomPass.tryHotReload();
            compositePass.tryHotReload();
            emissivePass.tryHotReload();
            std::printf("[L41] 着色器已尝试热重载。\n");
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

    /// 提交整个场景到 G-Buffer。
    auto drawScene = [&](gfx::Shader& shader) {
        shader.setInt("uAlbedoTex", 0);
        albedoTex->bind(0);

        auto submit = [&](const SceneObject& o, const gfx::Mesh& mesh) {
            shader.setMat4("uModel", o.model);
            shader.setMat3("uNormalMatrix", o.normalMatrix);
            shader.setVec3("uTint", o.tint);
            shader.setFloat("uSpecular", o.specular);
            mesh.draw();
        };

        submit(floorObj, ground);
        for (const SceneObject& o : objects) {
            submit(o, *meshes[o.meshIndex]);
        }
    };

    /// 全屏 pass 的公共前后处理：全屏 quad 覆盖每个像素，深度测试必须关，
    /// 否则四边形会被上一 pass 留下的深度挡掉（表现为一片漆黑）。
    auto drawFullscreen = [&]() {
        glDisable(GL_DEPTH_TEST);
        fullscreen.draw();
        glEnable(GL_DEPTH_TEST);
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
            for (size_t i = 0; i < lights.size(); ++i) {
                glm::vec3 p = lightBasePos[i];
                const float ph = static_cast<float>(i) * 1.7f;
                p.x += std::sin(animTime * 0.6f + ph) * 2.4f;
                p.z += std::cos(animTime * 0.45f + ph) * 2.0f;
                p.y += std::sin(animTime * 0.8f + ph) * 0.5f;
                lights[i].posRadius = glm::vec4(p, lights[i].posRadius.w);
            }
            glBindBuffer(GL_SHADER_STORAGE_BUFFER, lightSsbo);
            glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0,
                            static_cast<GLsizeiptr>(lights.size() * sizeof(Light)),
                            lights.data());
        }

        // =====================================================================
        // ① 几何 pass → G-Buffer
        // =====================================================================
        gfx::pushDebugGroup("L41.geometry");
        os.gbuffer.fbo->bind();
        glViewport(0, 0, os.width, os.height);
        // alpha = 0 标记「这里没有几何」。SSAO 与光照 pass 都靠它区分天空。
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        geometryPass.use();
        geometryPass.setMat4("uView", view);
        geometryPass.setMat4("uProjection", proj);
        drawScene(geometryPass);
        os.gbuffer.fbo->unbind();
        gfx::popDebugGroup();

        // =====================================================================
        // ② SSAO pass
        // =====================================================================
        gfx::pushDebugGroup("L41.ssao");
        os.ssao.fbo->bind();
        glClear(GL_COLOR_BUFFER_BIT);
        ssaoPass.use();
        ssaoPass.setInt("gPosition", 0);
        ssaoPass.setInt("gNormal", 1);
        ssaoPass.setInt("uNoiseTex", 2);
        os.gbuffer.position->bind(0);
        os.gbuffer.normal->bind(1);
        noiseTex->bind(2);
        // 一次性传完 64 个 vec3。逐个 setVec3 也行，但那是 64 次
        // glGetUniformLocation + 64 次 glUniform 调用，没必要。
        glUniform3fv(glGetUniformLocation(ssaoPass.id(), "uSamples"),
                     kSsaoKernelSize, &ssaoKernel[0].x);
        ssaoPass.setInt("uSampleCount", kSsaoKernelSize);
        ssaoPass.setFloat("uRadius", ssaoRadius);
        ssaoPass.setFloat("uBias", ssaoBias);
        ssaoPass.setFloat("uStrength", ssaoStrength);
        // 噪声按 4×4 平铺铺满屏幕：缩放系数 = 屏幕尺寸 / 噪声尺寸。
        ssaoPass.setVec2("uNoiseScale",
                         glm::vec2(static_cast<float>(os.width) / kNoiseDim,
                                   static_cast<float>(os.height) / kNoiseDim));
        ssaoPass.setMat4("uView", view);
        ssaoPass.setMat4("uProjection", proj);
        drawFullscreen();
        os.ssao.fbo->unbind();
        gfx::popDebugGroup();

        // =====================================================================
        // ③ SSAO 模糊
        // =====================================================================
        gfx::pushDebugGroup("L41.ssao_blur");
        os.ssaoBlur.fbo->bind();
        glClear(GL_COLOR_BUFFER_BIT);
        ssaoBlurPass.use();
        ssaoBlurPass.setInt("uSsaoTex", 0);
        os.ssao.tex->bind(0);
        drawFullscreen();
        os.ssaoBlur.fbo->unbind();
        gfx::popDebugGroup();

        // =====================================================================
        // ④ 光照 pass（MRT：HDR 场景色 + 亮部图）
        // =====================================================================
        gfx::pushDebugGroup("L41.lighting");
        os.hdr.fbo->bind();
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        lightingPass.use();
        lightingPass.setInt("gPosition", 0);
        lightingPass.setInt("gNormal", 1);
        lightingPass.setInt("gAlbedoSpec", 2);
        lightingPass.setInt("uSsaoTex", 3);
        os.gbuffer.position->bind(0);
        os.gbuffer.normal->bind(1);
        os.gbuffer.albedoSpec->bind(2);
        os.ssaoBlur.tex->bind(3);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, lightSsbo);
        lightingPass.setInt("uLightCount", static_cast<int>(lights.size()));
        lightingPass.setVec3("uCamPos", camera.position());
        lightingPass.setFloat("uAmbient", 0.35f);   // 环境项给足，AO 才看得出
        lightingPass.setBool("uUseSsao", useSsao);
        lightingPass.setFloat("uBloomThreshold", 1.0f);
        lightingPass.setFloat("uBloomKnee", 0.6f);
        drawFullscreen();
        gfx::popDebugGroup();

        // ---- 自发光灯泡：前向补画到 HDR 帧缓冲上 --------------------------------
        // 全屏 pass 不写深度，此刻 HDR 的深度缓冲还是空的。要让灯泡被前景
        // 几何正确遮挡，得先把 G-Buffer 的深度整张拷过来。
        gfx::pushDebugGroup("L41.emissive");
        glBindFramebuffer(GL_READ_FRAMEBUFFER, os.gbuffer.fbo->id());
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, os.hdr.fbo->id());
        glBlitFramebuffer(0, 0, os.width, os.height, 0, 0, os.width, os.height,
                          GL_DEPTH_BUFFER_BIT, GL_NEAREST);
        os.hdr.fbo->bind();
        emissivePass.use();
        emissivePass.setMat4("uView", view);
        emissivePass.setMat4("uProjection", proj);
        for (const Light& L : lights) {
            glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(L.posRadius));
            model = glm::scale(model, glm::vec3(0.32f));
            emissivePass.setMat4("uModel", model);
            emissivePass.setVec3("uEmissive", glm::vec3(L.color) * 0.35f);
            bulb.draw();
        }
        os.hdr.fbo->unbind();
        gfx::popDebugGroup();

        // =====================================================================
        // ⑤ Bloom：半分辨率 ping-pong 分离高斯
        // =====================================================================
        gfx::pushDebugGroup("L41.bloom");
        glViewport(0, 0, os.bloomWidth, os.bloomHeight);
        bloomPass.use();
        bloomPass.setInt("uSourceTex", 0);

        bool horizontal = true;
        bool firstIteration = true;
        const int totalPasses = useBloom ? bloomRounds * 2 : 0;
        for (int i = 0; i < totalPasses; ++i) {
            // 写 A 读 B、写 B 读 A，轮流交替。绝不能读写同一张纹理。
            const size_t writeIdx = horizontal ? 0u : 1u;
            os.bloomFbo[writeIdx]->bind();
            bloomPass.setBool("uHorizontal", horizontal);
            if (firstIteration) {
                // 第一趟从全分辨率的亮部图读，写进半分辨率目标 —— 采样时
                // 硬件的线性过滤顺手完成降采样。
                os.hdr.bright->bind(0);
                firstIteration = false;
            } else {
                os.bloomTex[1u - writeIdx]->bind(0);
            }
            drawFullscreen();
            os.bloomFbo[writeIdx]->unbind();
            horizontal = !horizontal;
        }
        // 最后一次写入的目标就是结果。totalPasses 为偶数时最后写的是索引 1。
        const size_t bloomResult = (totalPasses == 0) ? 0u
                                 : (horizontal ? 1u : 0u);
        gfx::popDebugGroup();

        // =====================================================================
        // ⑥ 合成 → 屏幕
        // =====================================================================
        gfx::pushDebugGroup("L41.composite");
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, window.width(), window.height());
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        compositePass.use();
        compositePass.setInt("uSceneTex", 0);
        compositePass.setInt("uBloomTex", 1);
        compositePass.setInt("uSsaoTex", 2);
        os.hdr.scene->bind(0);
        // 模式 3 要看未模糊的亮部原图，模式 5（索引 4）看模糊结果，
        // 其余情况用真正的 bloom 结果参与合成。
        if (mode == 3) {
            os.hdr.bright->bind(1);
        } else {
            os.bloomTex[bloomResult]->bind(1);
        }
        // 模式 1 看原始 SSAO，模式 2 看模糊后的。
        if (mode == 1) {
            os.ssao.tex->bind(2);
        } else {
            os.ssaoBlur.tex->bind(2);
        }
        compositePass.setBool("uUseBloom", useBloom && totalPasses > 0);
        compositePass.setFloat("uBloomStrength", bloomStrength);
        compositePass.setFloat("uExposure", exposure);
        compositePass.setInt("uTonemap", tonemap);
        // composite.frag 的 uMode：0/1 = 正常合成，2/3 = SSAO，4/5 = bloom 图。
        // 这里把课程的按键编号（0..4）映射成着色器的显示分支编号。
        const int shaderMode = (mode == 0) ? 0 : mode + 1;
        compositePass.setInt("uMode", shaderMode);
        drawFullscreen();
        gfx::popDebugGroup();

        const double frameMs = dt * 1000.0;
        avgFrameMs = (frameIndex == 0) ? frameMs : avgFrameMs * 0.94 + frameMs * 0.06;

        if (++frameIndex % 30 == 0) {
            char title[320];
            std::snprintf(title, sizeof(title),
                          "L41 — Screen Space Effects | %s | SSAO %s r=%.2f"
                          " | Bloom %s ×%.2f %d轮 | %s | 曝光 %.1f | %.2f ms | %.0f FPS",
                          modeName(mode),
                          useSsao ? "开" : "关", ssaoRadius,
                          useBloom ? "开" : "关", bloomStrength, bloomRounds,
                          tonemap == 1 ? "ACES" : "Reinhard", exposure,
                          avgFrameMs, avgFrameMs > 0.0 ? 1000.0 / avgFrameMs : 0.0);
            glfwSetWindowTitle(window.handle(), title);
        }
    });

    std::printf("[L41] 按 O 开关 SSAO：看墙角、球与地面的接触处有什么变化。\n");
    std::printf("[L41] 按 2 / 3 单看 SSAO：先看噪点，再看 4×4 模糊把它抹平的效果。\n");
    std::printf("[L41] 按 4 / 5 单看亮部与模糊结果：只有超过阈值的部分才会参与泛光。\n");
    std::printf("[L41] 按 N 改模糊轮数：轮数越多光晕越宽，代价是每轮两趟全屏带宽。\n");
    std::printf("[L41] 按 T 对比两条色调映射曲线，亮场景里差别最明显。\n");
    window.run();

    glDeleteBuffers(1, &lightSsbo);
    return 0;
}
