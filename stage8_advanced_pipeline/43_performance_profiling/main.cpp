// =============================================================================
// L43 — Performance Profiling（GPU 性能分析与瓶颈定位）
// =============================================================================
//
// ## 学习目标
//   1. 用 GL_TIME_ELAPSED / GL_TIMESTAMP 查询测出**每个 pass 各自的 GPU 耗时**
//   2. 理解为什么必须延迟若干帧读取查询结果，以及当帧读取的代价
//   3. 掌握「受控实验」这套方法：改一个变量，看哪个 pass 跟着变
//   4. 分清 CPU 瓶颈、GPU 瓶颈、垂直同步三种情况——优化错方向等于白干
//
// ## 原理
// 到 L42 为止，我们知道一帧由 7 个 pass 组成，但完全不知道时间花在哪。
// 「凭感觉优化」是渲染开发里最昂贵的习惯：几乎所有人第一次猜的瓶颈都是错的。
//
// ### 为什么 CPU 计时器测不到 GPU
// OpenGL 的绘制命令是**异步**的：glDrawElements 返回时，GPU 可能连上一帧
// 都没画完。用 std::chrono 包住一个 pass，量到的只是「把命令塞进队列花了
// 多久」——通常是几微秒，跟这个 pass 真正的 GPU 开销毫无关系。
//
// 想让 CPU 计时器「准」，只能在每个 pass 后面加 glFinish 把管线抽干。
// 但这样一来 CPU 和 GPU 就完全串行了：测量行为本身把性能改变了，量到的
// 数字不是原来那个程序的数字（按 F 键可以亲眼看到这件事）。
//
// ### 正确做法：让 GPU 自己记时间
// GPU 提供两种查询：
//   - `GL_TIME_ELAPSED`：glBeginQuery / glEndQuery 之间的 GPU 耗时。
//     **不能嵌套**——同一时刻只允许一个活跃的 TIME_ELAPSED 查询。
//   - `GL_TIMESTAMP`：glQueryCounter 打一个时间戳，两个时间戳相减得到跨度。
//     可以任意穿插，所以「整帧跨度」必须用它，不能用 TIME_ELAPSED 去套住
//     那 7 个 pass 的查询（那就是嵌套，驱动会报 GL_INVALID_OPERATION）。
//
// ### 为什么要延迟几帧读
// 查询结果要等 GPU 真的执行到那个位置才存在。刚 glEndQuery 就去读
// GL_QUERY_RESULT，驱动只能阻塞 CPU 等 GPU 追上来——这正是我们想避免的
// 同步点，而且它会让测量结果偏大（CPU 等待的时间被算进了帧时间）。
// 标准做法是环形缓冲：准备 N 组查询轮换使用，读第 N 帧之前的结果，
// 并且先用 `GL_QUERY_RESULT_AVAILABLE` 探一下，没准备好就放弃本帧计时。
// 本课 N = 3，够覆盖驱动内部 2~3 帧的缓冲深度。
//
// ### 受控实验：本课真正的方法论
// 有了逐 pass 数字之后，判断某个 pass 的瓶颈在哪，靠的不是读代码，而是
// 只改一个变量再看谁动了：
//
//   改分辨率（[ ]）    → 时间近似按像素数线性变化的 pass，是**填充率/带宽**受限
//   改光源数（- =）    → 只有 Lighting 跟着涨，说明它是**ALU**受限
//   改采样数（, .）    → SSAO 跟着涨，说明它是**纹理取样**受限
//   改物体数（I K）    → Shadow / G-Buffer 跟着涨，全屏 pass 一动不动，
//                        说明前者是**顶点/绘制调用**受限
//   什么都不改也有的时间 → 固定开销（FBO 切换、清屏、状态设置）
//
// 「延迟渲染的光照与场景复杂度无关」「屏幕空间效果的代价只跟分辨率有关」
// 这些前面几课反复讲的结论，在这一课可以自己量出来，而不是背下来。
//
// ## 常见陷阱
//   1. **用 CPU 计时器量 GPU**：命令异步提交，量到的是提交耗时。
//   2. **当帧读查询结果**：制造同步点，既拖慢程序又污染数据（按 F 复现）。
//   3. **嵌套 TIME_ELAPSED**：驱动直接报错。整帧跨度改用 GL_TIMESTAMP。
//   4. **开着垂直同步测帧率**：帧时间被钳在 16.67 / 6.94 ms，无论怎么优化
//      都「没变化」。按 V 关掉它再测（本课默认就是关的）。
//   5. **只看一帧的数字**：GPU 时钟会 boost/降频，首帧还有着色器编译和纹理
//      上传。必须多帧平滑，而且更该关注**相对占比**而不是绝对毫秒数。
//   6. **忘了看 CPU 那一侧**：如果 CPU 帧时间远大于 GPU 总时间，那么优化
//      任何 shader 都不会让帧率提高一点点——瓶颈在 CPU。反过来也一样。
//   7. **各 pass 之和 ≠ 整帧跨度**：差值是没被计时的空隙（swap、清屏、
//      驱动内部工作）。这个差值本身就是有用的信息。
//
// ## 操作方式
//   P            打印详细剖析报告（各 pass 耗时 + 占比条形图 + 当前负载参数）
//   [ / ]        渲染分辨率缩放 -/+（0.25 ~ 2.0）——测填充率瓶颈
//   - / =        点光源数量 -/+（1 ~ 64）——测 Lighting 的 ALU 瓶颈
//   , / .        SSAO 采样数 -/+（8 ~ 64）——测纹理取样瓶颈
//   ; / '        Bloom 模糊轮数 -/+（0 ~ 8）
//   I / K        场景物体数 +/-（测顶点与绘制调用瓶颈）
//   F            切换「当帧强制读取查询结果」——复现同步点的代价
//   V            切换垂直同步
//   B            切换 CPU 侧忙等（模拟 CPU 瓶颈，看 GPU 数字如何变化）
//   1 / 2        最终画面 / SSAO 可视化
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
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace {

constexpr int kSsaoKernelSize = 64;   // 上传给着色器的核大小（采样数可小于它）
constexpr int kNoiseDim       = 4;
constexpr int kShadowMapSize  = 2048;
constexpr int kMaxLights      = 64;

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
    return std::min((-kAttLinear + std::sqrt(disc)) / (2.0f * kAttQuadratic), 34.0f);
}

void forceNearest(const gfx::TexturePtr& tex) {
    glBindTexture(GL_TEXTURE_2D, tex->id());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, 0);
}

// =============================================================================
// GPU 剖析器：本课的主角
// =============================================================================
//
// 结构是一个深度为 kRing 的环形缓冲。每个槽位持有：
//   - 每个 pass 一个 GL_TIME_ELAPSED 查询
//   - 帧首尾各一个 GL_TIMESTAMP 查询
//
// 第 n 帧写第 (n % kRing) 个槽位；轮回到同一个槽位时，它的结果早就准备好了，
// 读取不会阻塞。这就是「延迟 N 帧读」的全部内容——概念简单，但少了它，
// 剖析器本身就成了最大的性能问题。
class GpuProfiler {
public:
    static constexpr int kRing = 3;

    explicit GpuProfiler(std::vector<std::string> passNames)
        : names_(std::move(passNames)) {
        const size_t n = names_.size();
        lastMs_.assign(n, 0.0);
        smoothedMs_.assign(n, 0.0);
        for (Slot& s : ring_) {
            s.passQuery.assign(n, 0);
            s.passUsed.assign(n, 0);
            glGenQueries(static_cast<GLsizei>(n), s.passQuery.data());
            glGenQueries(1, &s.frameBegin);
            glGenQueries(1, &s.frameEnd);
        }
    }

    ~GpuProfiler() {
        for (Slot& s : ring_) {
            glDeleteQueries(static_cast<GLsizei>(s.passQuery.size()), s.passQuery.data());
            glDeleteQueries(1, &s.frameBegin);
            glDeleteQueries(1, &s.frameEnd);
        }
    }

    GpuProfiler(const GpuProfiler&) = delete;
    GpuProfiler& operator=(const GpuProfiler&) = delete;

    /// 帧开始。@forceStall 为真时走「当帧读结果」的错误示范。
    void beginFrame(bool forceStall) {
        forceStall_ = forceStall;
        Slot& s = ring_[static_cast<size_t>(cursor_)];

        if (s.inFlight) {
            GLint available = 0;
            glGetQueryObjectiv(s.frameEnd, GL_QUERY_RESULT_AVAILABLE, &available);
            if (available == 0) {
                // 结果还没回来。两个选择：
                //   ① 阻塞等它——CPU 停下来等 GPU，正是我们想避免的
                //   ② 放弃本帧计时（本课的选择）
                // 环形深度够的话，这一支几乎不会走到；它存在是为了保证
                // 剖析器在任何情况下都不引入同步点。
                ++skippedFrames_;
                recording_ = false;
                return;
            }
            collect(s);
        }

        std::fill(s.passUsed.begin(), s.passUsed.end(), 0);
        recording_ = true;
        activePass_ = kNoPass;
        // 整帧跨度用 GL_TIMESTAMP：它不占用「活跃 TIME_ELAPSED 查询」这个
        // 独占资源，所以能安全地套在 7 个 pass 查询外面。
        glQueryCounter(s.frameBegin, GL_TIMESTAMP);
    }

    void beginPass(size_t index) {
        if (!recording_) return;
        Slot& s = ring_[static_cast<size_t>(cursor_)];
        if (index >= s.passQuery.size()) return;
        // TIME_ELAPSED 不能嵌套。这个断言式的保护能在重构管线时立刻发现
        // 「忘了 endPass」——否则驱动只会给一个含糊的 GL_INVALID_OPERATION。
        if (activePass_ != kNoPass) return;
        activePass_ = index;
        s.passUsed[index] = 1;
        glBeginQuery(GL_TIME_ELAPSED, s.passQuery[index]);
    }

    void endPass() {
        if (!recording_ || activePass_ == kNoPass) return;
        glEndQuery(GL_TIME_ELAPSED);
        activePass_ = kNoPass;
    }

    void endFrame() {
        if (!recording_) return;
        Slot& s = ring_[static_cast<size_t>(cursor_)];
        glQueryCounter(s.frameEnd, GL_TIMESTAMP);
        s.inFlight = true;

        if (forceStall_) {
            // 错误示范：立刻读结果。glGetQueryObject 在结果没准备好时会**阻塞**
            // CPU 直到 GPU 执行到那个位置。于是 CPU 与 GPU 无法重叠工作，
            // CPU 帧时间会一路涨到接近 GPU 帧时间，帧率明显下降。
            collect(s);
        }
        cursor_ = (cursor_ + 1) % kRing;
    }

    [[nodiscard]] const std::vector<std::string>& names() const { return names_; }
    [[nodiscard]] const std::vector<double>& passMs() const { return smoothedMs_; }
    [[nodiscard]] double frameSpanMs() const { return frameSpanMs_; }
    [[nodiscard]] long long skippedFrames() const { return skippedFrames_; }

    [[nodiscard]] double passSumMs() const {
        double sum = 0.0;
        for (double v : smoothedMs_) sum += v;
        return sum;
    }

private:
    struct Slot {
        std::vector<GLuint> passQuery;
        std::vector<char>   passUsed;
        GLuint frameBegin = 0;
        GLuint frameEnd   = 0;
        bool   inFlight   = false;
    };

    static constexpr size_t kNoPass = static_cast<size_t>(-1);

    static double ema(double prev, double cur) {
        return (prev <= 0.0) ? cur : prev * 0.92 + cur * 0.08;
    }

    void collect(Slot& s) {
        GLuint64 begin = 0, end = 0;
        glGetQueryObjectui64v(s.frameBegin, GL_QUERY_RESULT, &begin);
        glGetQueryObjectui64v(s.frameEnd,   GL_QUERY_RESULT, &end);
        frameSpanMs_ = ema(frameSpanMs_, static_cast<double>(end - begin) * 1e-6);

        for (size_t i = 0; i < s.passQuery.size(); ++i) {
            if (s.passUsed[i] == 0) {
                // 这个 pass 本帧没跑。绝不能去读它的查询对象——里面是上一轮的
                // 陈旧结果，读出来会把统计悄悄污染。
                lastMs_[i]     = 0.0;
                smoothedMs_[i] = ema(smoothedMs_[i], 0.0);
                continue;
            }
            GLuint64 ns = 0;
            glGetQueryObjectui64v(s.passQuery[i], GL_QUERY_RESULT, &ns);
            lastMs_[i]     = static_cast<double>(ns) * 1e-6;
            smoothedMs_[i] = ema(smoothedMs_[i], lastMs_[i]);
        }
        s.inFlight = false;
    }

    std::vector<std::string>   names_;
    std::vector<double>        lastMs_;
    std::vector<double>        smoothedMs_;
    std::array<Slot, kRing>    ring_{};
    int       cursor_        = 0;
    size_t    activePass_    = kNoPass;
    bool      recording_     = false;
    bool      forceStall_    = false;
    double    frameSpanMs_   = 0.0;
    long long skippedFrames_ = 0;
};

/// RAII 作用域计时：构造时 beginPass，析构时 endPass。
/// 用它而不是手写成对调用，是因为 pass 里有 early return（比如显示模式
/// 切换），漏掉 endPass 会让下一个 beginPass 撞上「查询嵌套」。
class ScopedGpuPass {
public:
    ScopedGpuPass(GpuProfiler& profiler, size_t index) : profiler_(profiler) {
        profiler_.beginPass(index);
    }
    ~ScopedGpuPass() { profiler_.endPass(); }
    ScopedGpuPass(const ScopedGpuPass&) = delete;
    ScopedGpuPass& operator=(const ScopedGpuPass&) = delete;

private:
    GpuProfiler& profiler_;
};

// =============================================================================
// 离屏资源
// =============================================================================

struct Offscreen {
    std::unique_ptr<gfx::Framebuffer> gbufferFbo;
    gfx::TexturePtr gPosition, gNormal, gAlbedoSpec;
    std::unique_ptr<gfx::Framebuffer> ssaoFbo, ssaoBlurFbo;
    gfx::TexturePtr ssaoTex, ssaoBlurTex;
    std::unique_ptr<gfx::Framebuffer> hdrFbo;
    gfx::TexturePtr hdrScene, hdrBright;
    std::array<std::unique_ptr<gfx::Framebuffer>, 2> bloomFbo;
    std::array<gfx::TexturePtr, 2> bloomTex;

    int width = 0, height = 0;
    int bloomWidth = 0, bloomHeight = 0;
};

Offscreen createOffscreen(int width, int height) {
    Offscreen os;
    os.width  = std::max(1, width);
    os.height = std::max(1, height);
    os.bloomWidth  = std::max(1, os.width / 2);
    os.bloomHeight = std::max(1, os.height / 2);

    os.gPosition   = gfx::Texture::createEmpty2D(os.width, os.height, GL_RGBA16F, GL_RGBA, GL_FLOAT);
    os.gNormal     = gfx::Texture::createEmpty2D(os.width, os.height, GL_RGBA16F, GL_RGBA, GL_FLOAT);
    os.gAlbedoSpec = gfx::Texture::createEmpty2D(os.width, os.height, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE);
    forceNearest(os.gPosition);
    forceNearest(os.gNormal);
    forceNearest(os.gAlbedoSpec);
    os.gbufferFbo = std::make_unique<gfx::Framebuffer>(os.width, os.height);
    os.gbufferFbo->bind();
    os.gbufferFbo->attachColor(os.gPosition);
    os.gbufferFbo->attachColor(os.gNormal);
    os.gbufferFbo->attachColor(os.gAlbedoSpec);
    os.gbufferFbo->attachDepthStencil();
    os.gbufferFbo->unbind();
    os.gbufferFbo->checkComplete("L43.gbuffer");

    os.ssaoTex = gfx::Texture::createEmpty2D(os.width, os.height, GL_R16F, GL_RED, GL_FLOAT);
    forceNearest(os.ssaoTex);
    os.ssaoFbo = std::make_unique<gfx::Framebuffer>(os.width, os.height);
    os.ssaoFbo->bind();
    os.ssaoFbo->attachColor(os.ssaoTex);
    os.ssaoFbo->unbind();
    os.ssaoFbo->checkComplete("L43.ssao");

    os.ssaoBlurTex = gfx::Texture::createEmpty2D(os.width, os.height, GL_R16F, GL_RED, GL_FLOAT);
    forceNearest(os.ssaoBlurTex);
    os.ssaoBlurFbo = std::make_unique<gfx::Framebuffer>(os.width, os.height);
    os.ssaoBlurFbo->bind();
    os.ssaoBlurFbo->attachColor(os.ssaoBlurTex);
    os.ssaoBlurFbo->unbind();
    os.ssaoBlurFbo->checkComplete("L43.ssaoBlur");

    os.hdrScene  = gfx::Texture::createEmpty2D(os.width, os.height, GL_RGBA16F, GL_RGBA, GL_FLOAT);
    os.hdrBright = gfx::Texture::createEmpty2D(os.width, os.height, GL_RGBA16F, GL_RGBA, GL_FLOAT);
    os.hdrFbo = std::make_unique<gfx::Framebuffer>(os.width, os.height);
    os.hdrFbo->bind();
    os.hdrFbo->attachColor(os.hdrScene);
    os.hdrFbo->attachColor(os.hdrBright);
    os.hdrFbo->attachDepthStencil();
    os.hdrFbo->unbind();
    os.hdrFbo->checkComplete("L43.hdr");

    for (int i = 0; i < 2; ++i) {
        os.bloomTex[static_cast<size_t>(i)] =
            gfx::Texture::createEmpty2D(os.bloomWidth, os.bloomHeight, GL_RGBA16F,
                                       GL_RGBA, GL_FLOAT);
        auto fbo = std::make_unique<gfx::Framebuffer>(os.bloomWidth, os.bloomHeight);
        fbo->bind();
        fbo->attachColor(os.bloomTex[static_cast<size_t>(i)]);
        fbo->unbind();
        fbo->checkComplete(i == 0 ? "L43.bloom0" : "L43.bloom1");
        os.bloomFbo[static_cast<size_t>(i)] = std::move(fbo);
    }
    return os;
}

std::vector<glm::vec3> makeSsaoKernel(int count) {
    std::mt19937 rng(42043);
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
    std::mt19937 rng(909043);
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
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, 0);
    gfx::labelObject(GL_TEXTURE, "L43.ssaoNoise", tex->id());
    return tex;
}

}  // namespace

int main() {
    gfx::Window::Config cfg;
    cfg.title  = "L43 — Performance Profiling";
    cfg.width  = 1280;
    cfg.height = 720;
    gfx::Window window(cfg);

    gfx::enableDebugOutput();
    gfx::printContextInfo();

    // GPU 计时查询依赖 GL_ARB_timer_query（GL 3.3 起进核心）。
    // 打印一下时间戳位数，让读者知道这个功能不是无条件可用的。
    {
        GLint timestampBits = 0;
        glGetQueryiv(GL_TIMESTAMP, GL_QUERY_COUNTER_BITS, &timestampBits);
        std::printf("[L43] GL_TIMESTAMP 计数器位宽: %d bit%s\n", timestampBits,
                    timestampBits == 0 ? "（驱动不支持时间戳查询！）" : "");
    }

    // 垂直同步默认关掉：开着它帧时间被钳在刷新率上，任何优化都「看不出效果」。
    bool vsync = false;
    glfwSwapInterval(0);

    // =========================================================================
    // 着色器：全部复用 L39~L42 已经写好的，本课不新增任何 GLSL
    // =========================================================================
    const std::string sh = "assets/shaders/";
    gfx::Shader shadowPass   (sh + "shadow_depth.vert", sh + "shadow_depth.frag");
    gfx::Shader geometryPass (sh + "gbuffer.vert",      sh + "gbuffer.frag");
    gfx::Shader ssaoPass     (sh + "post.vert",         sh + "ssao.frag");
    gfx::Shader ssaoBlurPass (sh + "post.vert",         sh + "ssao_blur.frag");
    gfx::Shader lightingPass (sh + "post.vert",         sh + "pipeline_lighting.frag");
    gfx::Shader bloomPass    (sh + "post.vert",         sh + "bloom_blur.frag");
    gfx::Shader compositePass(sh + "post.vert",         sh + "composite.frag");
    if (!shadowPass.valid() || !geometryPass.valid() || !ssaoPass.valid()
        || !ssaoBlurPass.valid() || !lightingPass.valid() || !bloomPass.valid()
        || !compositePass.valid()) {
        std::fprintf(stderr, "[L43] 着色器编译失败。\n");
        return 1;
    }

    // =========================================================================
    // 网格与贴图
    // =========================================================================
    gfx::Mesh cube(gfx::geometry::cube(1.0f), "L43.cube");
    gfx::Mesh sphere(gfx::geometry::sphere(0.5f, 32, 16), "L43.sphere");
    gfx::Mesh torus(gfx::geometry::torus(0.4f, 0.16f, 48, 24), "L43.torus");
    gfx::Mesh ground(gfx::geometry::plane(1.0f, 1.0f, 1, 1), "L43.ground");
    gfx::Mesh fullscreen(gfx::geometry::quad(2.0f), "L43.fullscreenQuad");
    const gfx::Mesh* meshes[3] = {&cube, &sphere, &torus};

    gfx::TexturePtr albedoTex =
        gfx::Texture::loadFromFile("assets/models/cube/checker.png", true, true);
    if (!albedoTex) {
        std::fprintf(stderr, "[L43] 贴图加载失败。\n");
        return 1;
    }

    // =========================================================================
    // 阴影贴图
    // =========================================================================
    gfx::TexturePtr shadowMap =
        gfx::Texture::createEmpty2D(kShadowMapSize, kShadowMapSize,
                                   GL_DEPTH_COMPONENT32F, GL_DEPTH_COMPONENT, GL_FLOAT);
    forceNearest(shadowMap);
    gfx::Framebuffer shadowFbo(kShadowMapSize, kShadowMapSize);
    shadowFbo.bind();
    shadowFbo.attachDepthTexture(shadowMap);
    shadowFbo.unbind();
    shadowFbo.checkComplete("L43.shadowMap");

    const glm::vec3 sunDir   = glm::normalize(glm::vec3(-0.42f, 0.78f, 0.42f));
    const glm::vec3 sunColor = glm::vec3(1.0f, 0.96f, 0.88f) * 2.0f;
    constexpr float kSceneHalf = 30.0f;
    const glm::mat4 lightSpaceMatrix =
        glm::ortho(-kSceneHalf, kSceneHalf, -kSceneHalf, kSceneHalf, 1.0f, 110.0f)
        * glm::lookAt(sunDir * 55.0f, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));

    // =========================================================================
    // 场景：一次性建满 kMaxObjects 个，靠 visibleObjects 控制实际提交多少。
    //
    // 「改物体数」这个旋钮的意义在于把**顶点处理 + 绘制调用**这一维度单独
    // 拎出来：它只影响 Shadow 与 G-Buffer 两个 pass，对后面 5 个全屏 pass
    // 一点影响都没有。这正是延迟渲染最重要的那句结论的实验证据。
    // =========================================================================
    constexpr int kMaxObjects = 400;
    std::vector<SceneObject> objects;
    objects.reserve(kMaxObjects);
    {
        std::mt19937 rng(1043);
        std::uniform_real_distribution<float> u(0.0f, 1.0f);
        for (int i = 0; i < kMaxObjects; ++i) {
            // 螺旋分布：物体数一变，密集程度平滑变化，不会突然出现一大块。
            const float t = static_cast<float>(i);
            const float ang = t * 0.62f;
            const float rad = 1.6f + std::sqrt(t) * 1.32f;
            SceneObject o;
            const glm::vec3 pos(std::cos(ang) * rad,
                                0.6f + u(rng) * 2.6f,
                                std::sin(ang) * rad);
            o.model = glm::translate(glm::mat4(1.0f), pos);
            o.model = glm::rotate(o.model, u(rng) * 6.28f, glm::vec3(0.0f, 1.0f, 0.0f));
            const float s = 0.7f + u(rng) * 1.1f;
            o.model = glm::scale(o.model, glm::vec3(s));
            o.normalMatrix = glm::transpose(glm::inverse(glm::mat3(o.model)));
            o.tint = glm::vec3(0.45f + u(rng) * 0.5f, 0.45f + u(rng) * 0.5f,
                               0.45f + u(rng) * 0.5f);
            o.specular  = 0.25f + u(rng) * 0.55f;
            o.meshIndex = i % 3;
            objects.push_back(o);
        }
    }

    SceneObject floorObj;
    floorObj.model = glm::scale(glm::mat4(1.0f), glm::vec3(64.0f, 1.0f, 64.0f));
    floorObj.normalMatrix = glm::transpose(glm::inverse(glm::mat3(floorObj.model)));
    floorObj.tint     = glm::vec3(0.58f);
    floorObj.specular = 0.1f;

    // =========================================================================
    // 光源：建满 kMaxLights，靠 lightCount 控制着色器里循环多少个。
    // =========================================================================
    std::vector<Light> lights;
    std::vector<glm::vec3> lightBasePos;
    lights.reserve(kMaxLights);
    {
        std::mt19937 rng(2043);
        std::uniform_real_distribution<float> u(0.0f, 1.0f);
        for (int i = 0; i < kMaxLights; ++i) {
            const float ang = static_cast<float>(i) * 0.97f;
            const float rad = 3.0f + std::sqrt(static_cast<float>(i)) * 3.1f;
            const glm::vec3 pos(std::cos(ang) * rad, 1.4f + u(rng) * 3.4f,
                                std::sin(ang) * rad);
            const glm::vec3 col =
                glm::vec3(0.35f + u(rng) * 0.65f, 0.35f + u(rng) * 0.65f,
                          0.35f + u(rng) * 0.65f) * (4.5f + u(rng) * 3.0f);
            Light L;
            L.posRadius = glm::vec4(pos, radiusForLight(col));
            L.color     = glm::vec4(col, 1.0f);
            lights.push_back(L);
            lightBasePos.push_back(pos);
        }
    }

    GLuint lightSsbo = 0;
    glGenBuffers(1, &lightSsbo);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, lightSsbo);
    glBufferData(GL_SHADER_STORAGE_BUFFER,
                 static_cast<GLsizeiptr>(lights.size() * sizeof(Light)),
                 lights.data(), GL_DYNAMIC_DRAW);
    gfx::labelObject(GL_BUFFER, "L43.lightSSBO", lightSsbo);

    const std::vector<glm::vec3> ssaoKernel = makeSsaoKernel(kSsaoKernelSize);
    gfx::TexturePtr noiseTex = makeNoiseTexture();

    // =========================================================================
    // 负载旋钮：本课的实验变量
    // =========================================================================
    float renderScale   = 1.0f;   // [ ]  分辨率缩放 → 填充率 / 带宽
    int   lightCount    = 16;     // - =  点光源数   → Lighting 的 ALU
    int   ssaoSamples   = 32;     // , .  SSAO 采样  → 纹理取样
    int   bloomRounds   = 3;      // ; '  模糊轮数   → 全屏带宽
    int   visibleObjects = 120;   // I K  物体数     → 顶点 / 绘制调用

    int   mode        = 0;        // 0=最终画面 1=SSAO
    bool  animate     = true;
    bool  forceStall  = false;    // F：当帧强制读查询结果（错误示范）
    bool  cpuBusyWait = false;    // B：模拟 CPU 瓶颈
    float animTime    = 0.0f;

    Offscreen os = createOffscreen(
        static_cast<int>(static_cast<float>(window.width()) * renderScale),
        static_cast<int>(static_cast<float>(window.height()) * renderScale));

    auto rebuildOffscreen = [&]() {
        os = createOffscreen(
            static_cast<int>(static_cast<float>(window.width()) * renderScale),
            static_cast<int>(static_cast<float>(window.height()) * renderScale));
        std::printf("[L43] 渲染分辨率: %d×%d（缩放 %.2f，窗口 %d×%d，像素数 %.2f M）\n",
                    os.width, os.height, renderScale, window.width(), window.height(),
                    static_cast<double>(os.width) * os.height / 1.0e6);
    };

    // =========================================================================
    // 剖析器
    // =========================================================================
    enum PassId {
        kShadow = 0, kGBuffer, kSsao, kSsaoBlur, kLighting, kBloom, kComposite,
        kPassCount
    };
    GpuProfiler profiler({"Shadow", "G-Buffer", "SSAO", "SSAO Blur",
                          "Lighting", "Bloom", "Composite"});

    // =========================================================================
    // 相机
    // =========================================================================
    gfx::Camera camera(glm::vec3(0.0f, 12.0f, 26.0f), glm::vec3(0.0f, 1.0f, 0.0f),
                      -90.0f, -24.0f);
    camera.setMovementSpeed(14.0f);
    camera.setNearFar(0.3f, 200.0f);

    window.setResizeCallback([&](int w, int h) {
        if (w <= 0 || h <= 0) return;
        rebuildOffscreen();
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

    glm::mat4 view{1.0f};
    glm::mat4 proj{1.0f};
    size_t bloomResult = 0;
    double cpuFrameMs  = 0.0;   // 两次帧回调之间的真实间隔（含 swap）
    double cpuSubmitMs = 0.0;   // CPU 把一帧的命令提交完所花的时间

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
        const int n = std::min(visibleObjects, static_cast<int>(objects.size()));
        for (int i = 0; i < n; ++i) {
            submit(objects[static_cast<size_t>(i)], *meshes[objects[static_cast<size_t>(i)].meshIndex]);
        }
    };

    auto drawFullscreen = [&]() {
        glDisable(GL_DEPTH_TEST);
        fullscreen.draw();
        glEnable(GL_DEPTH_TEST);
    };

    // =========================================================================
    // 剖析报告
    // =========================================================================
    //
    // 报告里刻意把四个数字并排放在一起，因为「优化哪里」这个决定完全取决于
    // 它们的相对大小：
    //
    //   逐 pass 之和   —— GPU 真正在干活的时间，也是唯一能靠改 shader 缩短的部分
    //   帧时间戳跨度   —— GPU 从帧首忙到帧尾的总跨度，减去上一项就是没被计时的空隙
    //   CPU 提交耗时   —— CPU 把命令塞进队列花的时间（正常情况下应该很小）
    //   CPU 帧时间     —— 两次帧回调之间的真实间隔，它才决定用户看到的帧率
    //
    // 如果 CPU 帧时间明显大于 GPU 跨度，GPU 在等 CPU（或等垂直同步），
    // 此时把某个 pass 优化掉一半，帧率一点都不会变。
    //
    // 报告默认每 kReportEvery 秒自动刷新一次，这样「拧一个旋钮 → 看数字怎么
    // 变」不必每拧一次就手按 P；想静下来细看时按 O 关掉自动刷新即可。
    bool             autoReport   = true;
    double           reportAccum  = 0.0;   // 距上次自动打印累积的秒数
    constexpr double kReportEvery = 2.0;   // 秒
    auto printReport = [&]() {
        const std::vector<std::string>& names = profiler.names();
        const std::vector<double>&      ms    = profiler.passMs();
        const double sum  = profiler.passSumMs();
        const double span = profiler.frameSpanMs();

        std::printf("\n[L43] ===== GPU 逐 pass 剖析（多帧 EMA 平滑） =====\n");
        for (size_t i = 0; i < names.size(); ++i) {
            const double pct = (sum > 0.0) ? ms[i] / sum * 100.0 : 0.0;
            char bar[52];
            const int barLen = std::min(50, static_cast<int>(pct * 0.5 + 0.5));
            for (int b = 0; b < barLen; ++b) bar[b] = '#';
            bar[barLen] = '\0';
            std::printf("  %-10s %7.3f ms  %5.1f%%  %s\n",
                        names[i].c_str(), ms[i], pct, bar);
        }
        std::printf("  ------------------------------------------------\n");
        std::printf("  逐 pass 之和   %7.3f ms\n", sum);
        std::printf("  帧时间戳跨度   %7.3f ms   （未计时空隙 %.3f ms：清屏、FBO 切换、"
                    "swap 之前的驱动开销）\n", span, std::max(0.0, span - sum));
        std::printf("  CPU 提交耗时   %7.3f ms   （只是把命令塞进队列，与 GPU 耗时无关）\n",
                    cpuSubmitMs);
        std::printf("  CPU 帧时间     %7.3f ms   (%.1f FPS) ← 用户实际感受到的\n",
                    cpuFrameMs, cpuFrameMs > 0.0 ? 1000.0 / cpuFrameMs : 0.0);
        std::printf("  放弃计时的帧数 %lld\n", profiler.skippedFrames());

        std::printf("[L43] 当前负载：%d×%d（%.2f M 像素，缩放 %.2f）| 光源 %d | "
                    "SSAO 采样 %d | Bloom %d 轮 | 物体 %d（每帧 %d 次 draw call）\n",
                    os.width, os.height,
                    static_cast<double>(os.width) * os.height / 1.0e6, renderScale,
                    lightCount, ssaoSamples, bloomRounds,
                    std::min(visibleObjects, static_cast<int>(objects.size())),
                    (std::min(visibleObjects, static_cast<int>(objects.size())) + 1) * 2);
        std::printf("[L43] 垂直同步 %s | 当帧强制读查询 %s | CPU 忙等 %s\n",
                    vsync ? "开" : "关", forceStall ? "开（错误示范）" : "关",
                    cpuBusyWait ? "开" : "关");

        // 瓶颈判读：这几行是本课的落点。
        if (span > 0.0 && cpuFrameMs > span * 1.25) {
            std::printf("[L43] 判读：CPU 帧时间远大于 GPU 跨度 → **瓶颈在 CPU 侧**"
                        "（或垂直同步）。此时优化任何着色器都不会提高帧率。\n");
        } else if (span > 0.0) {
            const auto it = std::max_element(ms.begin(), ms.end());
            const size_t worst = static_cast<size_t>(std::distance(ms.begin(), it));
            std::printf("[L43] 判读：GPU 是瓶颈，最贵的 pass 是「%s」。"
                        "优化它的收益上限就是它占的 %.1f%%——\n"
                        "      按 Amdahl 定律，把一个占 10%% 的 pass 优化到 0，整帧最多快 10%%。\n",
                        names[worst].c_str(),
                        (sum > 0.0) ? *it / sum * 100.0 : 0.0);
        }
        std::printf("[L43] 实验建议：先按 ] 把分辨率调到 2.0，看哪些 pass 的时间近似翻四倍"
                    "（那些就是填充率受限的）；\n"
                    "      再按 = 把光源加到 64，看是不是只有 Lighting 在涨；\n"
                    "      最后按 I 把物体加到 400，确认全屏 pass 一动不动。\n\n");
    };

    window.setKeyCallback([&](int key, int, int action, int) {
        if (action != GLFW_PRESS) return;
        if (key == GLFW_KEY_ESCAPE) glfwSetWindowShouldClose(window.handle(), GLFW_TRUE);
        if (key == GLFW_KEY_P) printReport();
        if (key == GLFW_KEY_O) {
            autoReport = !autoReport;
            std::printf("[L43] 自动报告：%s\n",
                        autoReport ? "开（每 2 秒刷新）" : "关（按 P 手动打印一次）");
        }

        // 分辨率缩放走离散档位，方便做「翻倍 / 减半」这种整齐的对照实验。
        static const float kScales[] = {0.25f, 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f};
        constexpr int kScaleCount = 8;
        if (key == GLFW_KEY_LEFT_BRACKET || key == GLFW_KEY_RIGHT_BRACKET) {
            int idx = 3;
            for (int i = 0; i < kScaleCount; ++i) {
                if (std::fabs(kScales[i] - renderScale) < 1e-4f) { idx = i; break; }
            }
            idx = std::clamp(idx + (key == GLFW_KEY_RIGHT_BRACKET ? 1 : -1), 0, kScaleCount - 1);
            renderScale = kScales[idx];
            rebuildOffscreen();
        }
        if (key == GLFW_KEY_MINUS || key == GLFW_KEY_KP_SUBTRACT) {
            lightCount = std::max(1, lightCount - 4);
            std::printf("[L43] 点光源: %d（只影响 Lighting pass）\n", lightCount);
        }
        if (key == GLFW_KEY_EQUAL || key == GLFW_KEY_KP_ADD) {
            lightCount = std::min(kMaxLights, lightCount + 4);
            std::printf("[L43] 点光源: %d（只影响 Lighting pass）\n", lightCount);
        }
        if (key == GLFW_KEY_COMMA) {
            ssaoSamples = std::max(8, ssaoSamples - 8);
            std::printf("[L43] SSAO 采样数: %d（只影响 SSAO pass）\n", ssaoSamples);
        }
        if (key == GLFW_KEY_PERIOD) {
            ssaoSamples = std::min(kSsaoKernelSize, ssaoSamples + 8);
            std::printf("[L43] SSAO 采样数: %d（只影响 SSAO pass）\n", ssaoSamples);
        }
        if (key == GLFW_KEY_SEMICOLON) {
            bloomRounds = std::max(0, bloomRounds - 1);
            std::printf("[L43] Bloom 轮数: %d（每轮 2 次全屏模糊）\n", bloomRounds);
        }
        if (key == GLFW_KEY_APOSTROPHE) {
            bloomRounds = std::min(8, bloomRounds + 1);
            std::printf("[L43] Bloom 轮数: %d（每轮 2 次全屏模糊）\n", bloomRounds);
        }
        if (key == GLFW_KEY_I || key == GLFW_KEY_K) {
            visibleObjects = std::clamp(visibleObjects + (key == GLFW_KEY_I ? 40 : -40),
                                        0, static_cast<int>(objects.size()));
            std::printf("[L43] 场景物体: %d（只影响 Shadow / G-Buffer 两个 pass）\n",
                        visibleObjects);
        }
        if (key == GLFW_KEY_F) {
            forceStall = !forceStall;
            if (forceStall) {
                std::printf("[L43] 已开启「当帧强制读取查询结果」——错误示范。\n");
                std::printf("      glGetQueryObject 会阻塞 CPU 直到 GPU 执行到那个位置，\n");
                std::printf("      于是 CPU 与 GPU 不再重叠：看 CPU 提交耗时怎么涨上去，\n");
                std::printf("      再看帧率怎么掉。测量行为本身改变了被测对象。\n");
            } else {
                std::printf("[L43] 已恢复延迟 %d 帧读取（正确做法）。\n", GpuProfiler::kRing);
            }
        }
        if (key == GLFW_KEY_V) {
            vsync = !vsync;
            glfwSwapInterval(vsync ? 1 : 0);
            std::printf("[L43] 垂直同步: %s%s\n", vsync ? "开" : "关",
                        vsync ? "（帧时间被钳在刷新率上，此时测优化效果没有意义）" : "");
        }
        if (key == GLFW_KEY_B) {
            cpuBusyWait = !cpuBusyWait;
            std::printf("[L43] CPU 忙等: %s%s\n", cpuBusyWait ? "开" : "关",
                        cpuBusyWait
                            ? "（每帧空转 8 ms 模拟 CPU 瓶颈：GPU 各 pass 的数字不会变，"
                              "但帧率掉了——这就是为什么必须两边都测）"
                            : "");
        }
        if (key == GLFW_KEY_1 || key == GLFW_KEY_2) {
            mode = key - GLFW_KEY_1;
            std::printf("[L43] 显示: %s\n", mode == 0 ? "最终画面" : "SSAO");
        }
        if (key == GLFW_KEY_SPACE) {
            animate = !animate;
            std::printf("[L43] 光源动画: %s\n", animate ? "开" : "暂停");
        }
        if (key == GLFW_KEY_R) {
            shadowPass.tryHotReload();
            geometryPass.tryHotReload();
            ssaoPass.tryHotReload();
            ssaoBlurPass.tryHotReload();
            lightingPass.tryHotReload();
            bloomPass.tryHotReload();
            compositePass.tryHotReload();
            std::printf("[L43] 着色器已尝试热重载。\n");
        }
    });

    int frameIndex = 0;

    window.setFrameCallback([&](float dt) {
        const auto cpuBegin = std::chrono::steady_clock::now();
        cpuFrameMs = cpuFrameMs <= 0.0 ? dt * 1000.0
                                       : cpuFrameMs * 0.92 + dt * 1000.0 * 0.08;

        // 每隔 kReportEvery 秒自动刷新一次剖析报告。放在渲染之前，读到的是上一帧
        // 已经就绪的平滑值，不引入任何同步点；周期性刷新才能看清「拧旋钮」的效果。
        if (autoReport) {
            reportAccum += dt;
            if (reportAccum >= kReportEvery) {
                reportAccum = 0.0;
                printReport();
            }
        }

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
                const float ph = static_cast<float>(i) * 0.83f;
                p.x += std::sin(animTime * 0.5f + ph) * 2.4f;
                p.z += std::cos(animTime * 0.4f + ph) * 2.0f;
                lights[i].posRadius = glm::vec4(p, lights[i].posRadius.w);
            }
            glBindBuffer(GL_SHADER_STORAGE_BUFFER, lightSsbo);
            glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0,
                            static_cast<GLsizeiptr>(lights.size() * sizeof(Light)),
                            lights.data());
        }

        profiler.beginFrame(forceStall);

        // ---- ① Shadow -------------------------------------------------------
        {
            ScopedGpuPass timed(profiler, kShadow);
            gfx::pushDebugGroup("L43.shadow");
            shadowFbo.bind();
            glViewport(0, 0, kShadowMapSize, kShadowMapSize);
            glClear(GL_DEPTH_BUFFER_BIT);
            shadowPass.use();
            shadowPass.setMat4("uLightSpaceMatrix", lightSpaceMatrix);
            drawScene(shadowPass, /*withMaterial=*/false);
            shadowFbo.unbind();
            gfx::popDebugGroup();
        }

        // ---- ② G-Buffer -----------------------------------------------------
        {
            ScopedGpuPass timed(profiler, kGBuffer);
            gfx::pushDebugGroup("L43.gbuffer");
            os.gbufferFbo->bind();
            glViewport(0, 0, os.width, os.height);
            glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            geometryPass.use();
            geometryPass.setMat4("uView", view);
            geometryPass.setMat4("uProjection", proj);
            drawScene(geometryPass, /*withMaterial=*/true);
            os.gbufferFbo->unbind();
            gfx::popDebugGroup();
        }

        // ---- ③ SSAO ---------------------------------------------------------
        {
            ScopedGpuPass timed(profiler, kSsao);
            gfx::pushDebugGroup("L43.ssao");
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
            // 核整个上传，但只用前 ssaoSamples 个——这样调采样数不需要重新上传，
            // 变量就干净地只剩「每个像素取多少次样」这一项。
            ssaoPass.setInt("uSampleCount", ssaoSamples);
            ssaoPass.setFloat("uRadius", 0.75f);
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
        }

        // ---- ④ SSAO Blur ----------------------------------------------------
        {
            ScopedGpuPass timed(profiler, kSsaoBlur);
            gfx::pushDebugGroup("L43.ssao_blur");
            os.ssaoBlurFbo->bind();
            glViewport(0, 0, os.width, os.height);
            glClear(GL_COLOR_BUFFER_BIT);
            ssaoBlurPass.use();
            ssaoBlurPass.setInt("uSsaoTex", 0);
            os.ssaoTex->bind(0);
            drawFullscreen();
            os.ssaoBlurFbo->unbind();
            gfx::popDebugGroup();
        }

        // ---- ⑤ Lighting -----------------------------------------------------
        {
            ScopedGpuPass timed(profiler, kLighting);
            gfx::pushDebugGroup("L43.lighting");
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
            os.ssaoBlurTex->bind(3);
            shadowMap->bind(4);
            glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, lightSsbo);
            lightingPass.setInt("uLightCount", lightCount);
            lightingPass.setVec3("uCamPos", camera.position());
            lightingPass.setFloat("uAmbient", 0.30f);
            lightingPass.setBool("uUseSsao", true);
            lightingPass.setBool("uUseShadow", true);
            lightingPass.setVec3("uSunDir", sunDir);
            lightingPass.setVec3("uSunColor", sunColor);
            lightingPass.setMat4("uLightSpaceMatrix", lightSpaceMatrix);
            lightingPass.setFloat("uShadowBias", 0.0035f);
            lightingPass.setFloat("uBloomThreshold", 1.0f);
            lightingPass.setFloat("uBloomKnee", 0.6f);
            drawFullscreen();
            os.hdrFbo->unbind();
            gfx::popDebugGroup();
        }

        // ---- ⑥ Bloom --------------------------------------------------------
        {
            ScopedGpuPass timed(profiler, kBloom);
            gfx::pushDebugGroup("L43.bloom");
            glViewport(0, 0, os.bloomWidth, os.bloomHeight);
            const int totalPasses = bloomRounds * 2;
            if (totalPasses == 0) {
                // 轮数调到 0 时必须把目标清干净。不清的话纹理里留着上一次的
                // 模糊结果，合成 pass 会把一张静止的旧光晕一直叠在画面上——
                // 这类「关掉了却还看得见」的现象在真实引擎里极难定位。
                os.bloomFbo[0]->bind();
                glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
                glClear(GL_COLOR_BUFFER_BIT);
                os.bloomFbo[0]->unbind();
                bloomResult = 0;
            } else {
                bloomPass.use();
                bloomPass.setInt("uSourceTex", 0);
                bool horizontal = true;
                bool firstIteration = true;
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
            }
            gfx::popDebugGroup();
        }

        // ---- ⑦ Composite ----------------------------------------------------
        {
            ScopedGpuPass timed(profiler, kComposite);
            gfx::pushDebugGroup("L43.composite");
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            // 离屏分辨率与窗口分辨率不一致时，这里靠归一化 UV 自动放大/缩小。
            // 这也是「动态分辨率」在真实引擎里的实现方式：负载一高就把离屏
            // 缩小，合成时再拉回全屏，玩家几乎察觉不到，帧率却稳住了。
            glViewport(0, 0, window.width(), window.height());
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            compositePass.use();
            compositePass.setInt("uSceneTex", 0);
            compositePass.setInt("uBloomTex", 1);
            compositePass.setInt("uSsaoTex", 2);
            os.hdrScene->bind(0);
            os.bloomTex[bloomResult]->bind(1);
            os.ssaoBlurTex->bind(2);
            compositePass.setBool("uUseBloom", bloomRounds > 0);
            compositePass.setFloat("uBloomStrength", 0.6f);
            compositePass.setFloat("uExposure", 1.0f);
            compositePass.setInt("uTonemap", 1);
            compositePass.setInt("uMode", mode == 1 ? 3 : 0);
            drawFullscreen();
            gfx::popDebugGroup();
        }

        profiler.endFrame();

        // CPU 提交耗时：从帧回调开头到所有命令提交完毕。正常情况下这个数字
        // 远小于 GPU 跨度——因为 GPU 还在啃前几帧的活。按 F 之后再看它。
        const auto cpuEnd = std::chrono::steady_clock::now();
        const double submitMs =
            std::chrono::duration<double, std::milli>(cpuEnd - cpuBegin).count();
        cpuSubmitMs = cpuSubmitMs <= 0.0 ? submitMs : cpuSubmitMs * 0.92 + submitMs * 0.08;

        if (cpuBusyWait) {
            // 纯 CPU 空转，一条 GL 命令都不发。GPU 各 pass 的耗时完全不变，
            // 但帧率掉下来了——这就是「GPU 数字全绿、帧率依然很差」的经典场面。
            const auto until = cpuEnd + std::chrono::milliseconds(8);
            while (std::chrono::steady_clock::now() < until) { /* spin */ }
        }

        if (++frameIndex % 30 == 0) {
            char title[320];
            std::snprintf(title, sizeof(title),
                          "L43 — Performance Profiling | %dx%d(%.2fx) | 光源 %d | "
                          "SSAO %d | Bloom %d | 物体 %d | GPU %.2f ms | CPU %.2f ms | %.0f FPS",
                          os.width, os.height, renderScale, lightCount, ssaoSamples,
                          bloomRounds,
                          std::min(visibleObjects, static_cast<int>(objects.size())),
                          profiler.frameSpanMs(), cpuFrameMs,
                          cpuFrameMs > 0.0 ? 1000.0 / cpuFrameMs : 0.0);
            glfwSetWindowTitle(window.handle(), title);
        }
    });

    std::printf("[L43] 剖析器就绪：%d 组查询轮换，延迟 %d 帧读结果。\n",
                GpuProfiler::kRing, GpuProfiler::kRing);
    std::printf("[L43] 报告每 2 秒自动刷新（O 键开关，P 键手动打印一次），"
                "然后用 [ ] - = , . ; ' I K 做受控实验。\n");
    std::printf("[L43] 先让画面跑十几秒再看数字——GPU 需要时间升到稳定频率。\n");
    window.run();

    glDeleteBuffers(1, &lightSsbo);
    return 0;
}
