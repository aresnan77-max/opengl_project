// =============================================================================
// 第 35 课 — 原子计数（Atomic Counters）：并行写冲突与无锁计数
// =============================================================================
//
// 学习目标：
//   * 亲眼看到**数据竞态**：几十万个线程同时给同一个变量加 1 时，
//     普通的 `x = x + 1` 会丢掉大量计数，且每帧结果都不同。
//   * 区分 OpenGL 的两套原子设施及各自的适用场景：
//       - 原子计数器（atomic_uint / GL_ATOMIC_COUNTER_BUFFER）
//         专用硬件路径，只能加减和读，适合「统计个数」「分配唯一序号」。
//       - SSBO 原子函数（atomicAdd / Min / Max / Exchange / CompSwap）
//         能作用于缓冲里任意 uint 位置，适合直方图这种「加到第 i 个槽」。
//   * 掌握计数器的复位、屏障与回读，以及回读带来的**管线停顿**代价。
//
// 本课载体是图像亮度直方图：每个像素算出亮度后往对应的 bin 上加 1。
// 512×512 = 26 万个线程争抢 256 个槽位，平均每个槽位有上千次并发写入，
// 竞态效应极其明显——这正是需要的教学效果。
//
// 三个关键陷阱：
//   * **忘记清零**：计数器和直方图缓冲必须每帧清零，否则数值一路累加。
//     清零要用 glClearBufferSubData（GPU 端清），而不是传一个 CPU 数组。
//   * **屏障位用错**：原子计数器的写入要用 GL_ATOMIC_COUNTER_BARRIER_BIT，
//     SSBO 的写入要用 GL_SHADER_STORAGE_BARRIER_BIT。两者不能互相代替。
//   * **回读即停顿**：glGetBufferSubData 会强制 CPU 等 GPU 干完活，
//     直接把 CPU/GPU 的并行流水打断。本课刻意每 30 帧才回读一次，并把
//     停顿耗时打印出来，让这个代价变得可见。
//
// 操作方式：
//   1           — 原子操作 开/关（关掉即可看到丢计数）
//   2           — 切换统计源：贴图 / 程序化渐变
//   +/-         — 调整「亮像素」阈值
//   R           — 热重载计算着色器
//   ESC         — 退出
// =============================================================================

#include "Debug.h"
#include "Geometry.h"
#include "Mesh.h"
#include "Shader.h"
#include "Texture.h"
#include "Window.h"

#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <string>

namespace {

constexpr int kBinCount  = 256;
constexpr int kLocalSize = 16;   // 必须与 histogram.comp 的 local_size_x/y 一致

std::string findAssetsRoot() {
    namespace fs = std::filesystem;
    fs::path dir = fs::current_path();
    for (int i = 0; i < 6; ++i) {
        const fs::path candidate = dir / "assets";
        if (fs::exists(candidate) && fs::is_directory(candidate)) return candidate.string();
        if (!dir.has_parent_path()) break;
        dir = dir.parent_path();
    }
    std::fprintf(stderr, "[L35] 找不到 assets 目录\n");
    return "assets";
}

}  // namespace

int main() {
    gfx::Window window({"L35 — 原子计数：竞态与无锁统计", 1280, 720});

    const std::string assets = findAssetsRoot();
    const std::string sh = assets + "/shaders/";

    gfx::Shader hist = gfx::Shader::computeFromFile(sh + "histogram.comp");
    gfx::Shader barShader(sh + "histogram_draw.vert", sh + "histogram_draw.frag");
    gfx::Shader blit(sh + "post.vert", sh + "blit.frag");
    gfx::Shader genImage = gfx::Shader::computeFromFile(sh + "compute_image.comp");
    if (!hist.valid() || !barShader.valid() || !blit.valid() || !genImage.valid()) return 1;

    // --- 统计源 A：真实贴图 ------------------------------------------------
    // 用线性加载（srgb=false）：我们要统计的是贴图里**存的数值**，
    // 若按 sRGB 加载，GPU 会先做 gamma 解码，直方图统计的就不是原始数据了。
    gfx::TexturePtr photo = gfx::Texture::loadFromFile(
        assets + "/textures/pbr/rusted_iron/rusted_albedo.png", false, false);
    if (!photo) return 1;
    std::printf("[L35] 统计源贴图: %d x %d\n", photo->width(), photo->height());

    // --- 统计源 B：计算着色器现场生成的渐变图（复用 L33 的着色器）--------
    constexpr int kGenSize = 512;
    GLuint genTex = 0;
    glGenTextures(1, &genTex);
    glBindTexture(GL_TEXTURE_2D, genTex);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA32F, kGenSize, kGenSize);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gfx::labelObject(GL_TEXTURE, "L35.genTex", genTex);

    // --- 直方图 SSBO（binding 0）------------------------------------------
    GLuint histSsbo = 0;
    glGenBuffers(1, &histSsbo);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, histSsbo);
    glBufferData(GL_SHADER_STORAGE_BUFFER,
                 kBinCount * static_cast<GLsizeiptr>(sizeof(GLuint)),
                 nullptr, GL_DYNAMIC_COPY);
    gfx::labelObject(GL_BUFFER, "L35.histogramSSBO", histSsbo);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, histSsbo);

    // --- 原子计数器缓冲（binding 0，与 SSBO 的 binding 0 互不冲突）-------
    // 重点：GL_ATOMIC_COUNTER_BUFFER 与 GL_SHADER_STORAGE_BUFFER 是两套
    // **独立编号**的绑定点集合，都用 binding 0 完全没问题。
    // 这一点常被误解为「binding 号必须全局唯一」。
    GLuint counterBuf = 0;
    glGenBuffers(1, &counterBuf);
    glBindBuffer(GL_ATOMIC_COUNTER_BUFFER, counterBuf);
    glBufferData(GL_ATOMIC_COUNTER_BUFFER, sizeof(GLuint), nullptr, GL_DYNAMIC_COPY);
    gfx::labelObject(GL_BUFFER, "L35.atomicCounter", counterBuf);
    glBindBufferBase(GL_ATOMIC_COUNTER_BUFFER, 0, counterBuf);

    gfx::Mesh screenQuad(gfx::geometry::quad(2.0f), "L35.screenQuad");

    // 空 VAO：柱状图同样是无 VBO 绘制（顶点靠 gl_VertexID 推导）。
    GLuint emptyVao = 0;
    glGenVertexArrays(1, &emptyVao);

    bool  useAtomic = true;
    bool  usePhoto  = true;
    float threshold = 0.6f;
    int   frame     = 0;
    GLuint maxBin   = 1;

    window.setKeyCallback([&](int key, int, int action, int) {
        if (action != GLFW_PRESS) return;
        if (key == GLFW_KEY_ESCAPE) glfwSetWindowShouldClose(window.handle(), GLFW_TRUE);
        if (key == GLFW_KEY_1) {
            useAtomic = !useAtomic;
            std::printf("[L35] 原子操作: %s%s\n", useAtomic ? "开" : "关",
                        useAtomic ? "" : "  <- 注意下面的总和会小于像素总数，且每帧变化");
        }
        if (key == GLFW_KEY_2) {
            usePhoto = !usePhoto;
            std::printf("[L35] 统计源: %s\n", usePhoto ? "锈铁贴图" : "计算着色器渐变图");
        }
        if (key == GLFW_KEY_EQUAL || key == GLFW_KEY_KP_ADD) {
            threshold = std::min(threshold + 0.05f, 1.0f);
            std::printf("[L35] 亮像素阈值: %.2f\n", threshold);
        }
        if (key == GLFW_KEY_MINUS || key == GLFW_KEY_KP_SUBTRACT) {
            threshold = std::max(threshold - 0.05f, 0.0f);
            std::printf("[L35] 亮像素阈值: %.2f\n", threshold);
        }
        if (key == GLFW_KEY_R) std::printf("[L35] 热重载: %s\n", hist.tryHotReload() ? "ok" : "-");
    });

    glDisable(GL_DEPTH_TEST);

    window.setFrameCallback([&](float) {
        const float t = static_cast<float>(glfwGetTime());

        // ============ 可选：现场生成统计源 B ============
        if (!usePhoto) {
            gfx::pushDebugGroup("L35.genImage");
            genImage.use();
            genImage.setFloat("uTime", t);
            genImage.setInt("uMode", 1);
            glBindImageTexture(0, genTex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA32F);
            genImage.dispatch((kGenSize + 15) / 16, (kGenSize + 15) / 16, 1);
            glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);
            gfx::popDebugGroup();
        }

        const int srcW = usePhoto ? photo->width()  : kGenSize;
        const int srcH = usePhoto ? photo->height() : kGenSize;

        // ============ 每帧清零：在 GPU 端做，不回传 CPU 数组 ============
        // glClearBufferSubData 是「用一个模板值填充缓冲」的 GPU 端操作，
        // 比 glBufferSubData 传一个 256 项的零数组更高效，也更能表达意图。
        const GLuint zero = 0;
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, histSsbo);
        glClearBufferSubData(GL_SHADER_STORAGE_BUFFER, GL_R32UI, 0,
                             kBinCount * static_cast<GLsizeiptr>(sizeof(GLuint)),
                             GL_RED_INTEGER, GL_UNSIGNED_INT, &zero);
        glBindBuffer(GL_ATOMIC_COUNTER_BUFFER, counterBuf);
        glClearBufferSubData(GL_ATOMIC_COUNTER_BUFFER, GL_R32UI, 0, sizeof(GLuint),
                             GL_RED_INTEGER, GL_UNSIGNED_INT, &zero);

        // 清零属于「缓冲更新」，要让后续的着色器读写看到它，需要这个屏障位。
        glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);

        // ============ 统计 pass ============
        gfx::pushDebugGroup("L35.histogram");
        hist.use();
        hist.setInt("uSource", 0);
        hist.setBool("uUseAtomic", useAtomic);
        hist.setFloat("uBrightThreshold", threshold);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, usePhoto ? photo->id() : genTex);

        // 两个缓冲都要重新绑（上面清零时改过 GL_*_BUFFER 的当前绑定，
        // 但 glBindBufferBase 建立的索引绑定不受影响；这里重绑是为了明确表达依赖）。
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, histSsbo);
        glBindBufferBase(GL_ATOMIC_COUNTER_BUFFER, 0, counterBuf);

        hist.dispatch(static_cast<GLuint>((srcW + kLocalSize - 1) / kLocalSize),
                      static_cast<GLuint>((srcH + kLocalSize - 1) / kLocalSize), 1);
        gfx::popDebugGroup();

        // 两类写入 → 两个屏障位，缺一不可。
        glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT | GL_ATOMIC_COUNTER_BARRIER_BIT);

        // ============ 周期性回读：演示管线停顿 ============
        if (++frame % 30 == 0) {
            const auto t0 = std::chrono::high_resolution_clock::now();

            std::array<GLuint, kBinCount> bins{};
            glBindBuffer(GL_SHADER_STORAGE_BUFFER, histSsbo);
            glGetBufferSubData(GL_SHADER_STORAGE_BUFFER, 0,
                               kBinCount * static_cast<GLsizeiptr>(sizeof(GLuint)),
                               bins.data());

            GLuint brightCount = 0;
            glBindBuffer(GL_ATOMIC_COUNTER_BUFFER, counterBuf);
            glGetBufferSubData(GL_ATOMIC_COUNTER_BUFFER, 0, sizeof(GLuint), &brightCount);

            const auto t1 = std::chrono::high_resolution_clock::now();
            const double stallMs =
                std::chrono::duration<double, std::milli>(t1 - t0).count();

            // 直方图总和应当**精确等于**像素总数。原子操作关闭时会明显偏小，
            // 这个差值就是被竞态吃掉的计数。
            unsigned long long sum = 0;
            maxBin = 1;
            for (GLuint b : bins) {
                sum += b;
                maxBin = std::max(maxBin, b);
            }
            const unsigned long long expected =
                static_cast<unsigned long long>(srcW) * static_cast<unsigned long long>(srcH);

            std::printf("[L35] 原子=%s | 总和 %llu / 应为 %llu",
                        useAtomic ? "开" : "关", sum, expected);
            if (sum != expected) {
                std::printf("  ** 丢失 %llu 次计数 (%.2f%%) **",
                            expected - sum,
                            100.0 * static_cast<double>(expected - sum) /
                                static_cast<double>(expected));
            }
            std::printf(" | 亮像素 %u | 回读停顿 %.2f ms\n", brightCount, stallMs);
        }

        // ============ 显示：上半屏源图，下半屏直方图 ============
        glViewport(0, 0, window.width(), window.height());
        glClearColor(0.05f, 0.05f, 0.07f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);

        gfx::pushDebugGroup("L35.showSource");
        // 源图只画在上半屏，用 viewport 裁出来即可。
        glViewport(0, window.height() / 2, window.width(), window.height() / 2);
        blit.use();
        blit.setInt("uTexture", 0);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, usePhoto ? photo->id() : genTex);
        screenQuad.draw();
        gfx::popDebugGroup();

        gfx::pushDebugGroup("L35.showHistogram");
        glViewport(0, 0, window.width(), window.height() / 2);
        barShader.use();
        barShader.setFloat("uMaxBin", static_cast<float>(maxBin));
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, histSsbo);
        glBindVertexArray(emptyVao);
        // 256 根柱子 × 6 个顶点，全部由 gl_VertexID 推导，没有顶点缓冲。
        glDrawArrays(GL_TRIANGLES, 0, kBinCount * 6);
        glBindVertexArray(0);
        gfx::popDebugGroup();
    });

    std::printf("[L35] 按 1 关掉原子操作，看控制台里「丢失了多少次计数」。\n");
    std::printf("[L35] 上半屏是统计源，下半屏是 GPU 算出并直接画出的直方图。\n");
    window.run();

    glDeleteBuffers(1, &histSsbo);
    glDeleteBuffers(1, &counterBuf);
    glDeleteTextures(1, &genTex);
    glDeleteVertexArrays(1, &emptyVao);
    return 0;
}
