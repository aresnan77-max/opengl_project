// =============================================================================
// 第 33 课 — 计算着色器（Compute Shaders）：GPU 通用计算入门
// =============================================================================
//
// 学习目标：
//   * 理解计算着色器与图形管线的根本区别：它**不在**渲染管线里，没有顶点、
//     没有图元、没有片元，只有一个由你自己定义的线程网格。
//   * 掌握三层线程编号模型：
//       glDispatchCompute(gx, gy, gz)        —— 派发多少个工作组
//       layout(local_size_x/y/z)             —— 每个工作组内多少线程
//       gl_GlobalInvocationID                —— 我是全局第几号线程
//   * 掌握 image2D / glBindImageTexture：让着色器**按整数坐标随机写入**纹理，
//     这是 sampler 做不到的（sampler 只读、且经过过滤）。
//   * 理解内存屏障 glMemoryBarrier()：计算着色器的写入对后续的采样**不是**
//     自动可见的，必须显式插屏障，否则会读到上一帧甚至垃圾数据。
//
// 本课流程（典型的 compute → 显示 两段式）：
//   1. 计算 pass：把一张 RGBA32F 纹理以 image 形式绑到 binding 0，
//      派发 ceil(W/16) × ceil(H/16) 个工作组，每个线程写一个像素。
//   2. glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT)
//   3. 显示 pass：把这张纹理当普通 sampler2D 全屏铺出来。
//
// 三个常见陷阱：
//   * **越界写入**：全局线程数是 local_size 的整数倍，通常大于图像尺寸，
//     着色器里必须判越界 return（见 compute_image.comp）。
//   * **忘记屏障**：不插 glMemoryBarrier 时画面可能正常（驱动碰巧同步了），
//     换台机器就闪烁或撕裂——是最典型的「在我机器上是好的」类 bug。
//   * **格式不匹配**：layout(rgba32f) 必须与 glTexStorage2D 的内部格式一致。
//     不一致时行为未定义，往常表现为全黑。
//
// 操作方式：
//   1/2/3       — 切换计算内容：线程号渐变 / 同心波纹 / Mandelbrot
//   4           — 切换工作组大小演示：16×16（默认）vs 1×1（故意的坏配置）
//   R           — 热重载计算着色器
//   ESC         — 退出
// =============================================================================

#include "Debug.h"
#include "Geometry.h"
#include "Mesh.h"
#include "Shader.h"
#include "Window.h"

#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include <cstdio>
#include <filesystem>
#include <string>

namespace {

// 计算图像的分辨率。与窗口分辨率解耦：计算着色器的线程网格由我们自己
// 决定，跟屏幕多大没有必然联系。
constexpr int kImageW = 1024;
constexpr int kImageH = 1024;

// 必须与 compute_image.comp 里 local_size_x/y 的声明一致。
// 这个常量在 CPU 侧算工作组个数时用到——两边不一致是经典 bug 来源，
// 因此这里显式写成常量并注释提醒。
constexpr int kLocalSize = 16;

std::string findAssetsRoot() {
    namespace fs = std::filesystem;
    fs::path dir = fs::current_path();
    for (int i = 0; i < 6; ++i) {
        const fs::path candidate = dir / "assets";
        if (fs::exists(candidate) && fs::is_directory(candidate)) return candidate.string();
        if (!dir.has_parent_path()) break;
        dir = dir.parent_path();
    }
    std::fprintf(stderr, "[L33] 找不到 assets 目录\n");
    return "assets";
}

}  // namespace

int main() {
    gfx::Window window({"L33 — 计算着色器：GPU 通用计算", 1024, 1024});

    const std::string assets = findAssetsRoot();
    const std::string sh = assets + "/shaders/";

    // 计算着色器自成一个 program，用专门的静态工厂构造。
    gfx::Shader compute = gfx::Shader::computeFromFile(sh + "compute_image.comp");
    gfx::Shader blit(sh + "post.vert", sh + "blit.frag");
    if (!compute.valid() || !blit.valid()) return 1;

    // --- 打印硬件的计算能力上限 -------------------------------------------
    // 这些上限是真实存在的约束：派发超过 MAX_COMPUTE_WORK_GROUP_COUNT 会
    // 直接报 GL_INVALID_VALUE，而 local_size 超过 MAX_WORK_GROUP_SIZE /
    // INVOCATIONS 会在编译期失败。写计算着色器前先看一眼很有必要。
    GLint maxCount[3], maxSize[3], maxInvocations = 0, maxShared = 0;
    for (int i = 0; i < 3; ++i) {
        glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_COUNT, i, &maxCount[i]);
        glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_SIZE,  i, &maxSize[i]);
    }
    glGetIntegerv(GL_MAX_COMPUTE_WORK_GROUP_INVOCATIONS, &maxInvocations);
    glGetIntegerv(GL_MAX_COMPUTE_SHARED_MEMORY_SIZE, &maxShared);
    std::printf("[L33] 最大工作组数量  : %d x %d x %d\n", maxCount[0], maxCount[1], maxCount[2]);
    std::printf("[L33] 最大工作组尺寸  : %d x %d x %d\n", maxSize[0], maxSize[1], maxSize[2]);
    std::printf("[L33] 单组最大线程数  : %d\n", maxInvocations);
    std::printf("[L33] 组内共享内存    : %d 字节\n", maxShared);

    // --- 创建可写图像（image）--------------------------------------------
    // 关键点：内部格式用 GL_RGBA32F，与着色器里 layout(rgba32f) 严格对应。
    // 用 glTexStorage2D 分配不可变存储（immutable storage）——这是现代
    // 写法，比 glTexImage2D 更适合作为 image 绑定的目标。
    GLuint image = 0;
    glGenTextures(1, &image);
    glBindTexture(GL_TEXTURE_2D, image);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA32F, kImageW, kImageH);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gfx::labelObject(GL_TEXTURE, "L33.computeImage", image);

    gfx::Mesh screenQuad(gfx::geometry::quad(2.0f), "L33.screenQuad");

    int  mode      = 1;
    bool tinyGroup = false;

    window.setKeyCallback([&](int key, int, int action, int) {
        if (action != GLFW_PRESS) return;
        if (key == GLFW_KEY_ESCAPE) glfwSetWindowShouldClose(window.handle(), GLFW_TRUE);
        if (key == GLFW_KEY_1) { mode = 0; std::printf("[L33] 模式: 线程号渐变\n"); }
        if (key == GLFW_KEY_2) { mode = 1; std::printf("[L33] 模式: 同心波纹\n"); }
        if (key == GLFW_KEY_3) { mode = 2; std::printf("[L33] 模式: Mandelbrot（线程发散）\n"); }
        if (key == GLFW_KEY_4) {
            tinyGroup = !tinyGroup;
            // 注意：这里只是改变**派发的工作组数**，着色器里的 local_size
            // 仍是 16×16。所以「1×1 组」模式下总线程数会是正常的 1/256，
            // 只有左下角 1/256 的区域被更新——正好演示两边不一致的后果。
            std::printf("[L33] 派发规模: %s\n",
                        tinyGroup ? "故意只派发 1/16 x 1/16 的工作组（画面只有一角更新）"
                                  : "正常 ceil(W/16) x ceil(H/16)");
        }
        if (key == GLFW_KEY_R) std::printf("[L33] 热重载: %s\n", compute.tryHotReload() ? "ok" : "-");
    });

    window.setFrameCallback([&](float) {
        const float t = static_cast<float>(glfwGetTime());

        // ============ 第 1 段：计算 pass ============
        gfx::pushDebugGroup("L33.compute");
        compute.use();
        compute.setFloat("uTime", t);
        compute.setInt("uMode", mode);

        // 把纹理以「可写图像」的身份绑到 binding 0。
        // 注意这与 glBindTexture + 纹理单元是两套独立的绑定点：
        // 前者给 image2D 用（可写），后者给 sampler2D 用（只读）。
        glBindImageTexture(0, image, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA32F);

        // 工作组数 = ceil(图像尺寸 / local_size)。用向上取整而不是整除，
        // 否则右边和上边不足一组的那几行像素永远不会被写到。
        const int groupsX = (kImageW + kLocalSize - 1) / kLocalSize;
        const int groupsY = (kImageH + kLocalSize - 1) / kLocalSize;
        const int gx = tinyGroup ? groupsX / 16 : groupsX;
        const int gy = tinyGroup ? groupsY / 16 : groupsY;
        compute.dispatch(static_cast<GLuint>(gx), static_cast<GLuint>(gy), 1);
        gfx::popDebugGroup();

        // ============ 屏障：让计算的写入对后面的采样可见 ============
        // GL_SHADER_IMAGE_ACCESS_BARRIER_BIT 针对的是 imageStore 的写入；
        // 缺了它，下面 texture() 采样到的内容在规范上是未定义的。
        glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);

        // ============ 第 2 段：显示 pass ============
        gfx::pushDebugGroup("L33.blit");
        glViewport(0, 0, window.width(), window.height());
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glDisable(GL_DEPTH_TEST);

        blit.use();
        blit.setInt("uTexture", 0);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, image);
        screenQuad.draw();
        gfx::popDebugGroup();
    });

    std::printf("[L33] 画面完全由计算着色器逐像素写出，没有任何几何体参与着色。\n");
    std::printf("[L33] 按 1/2/3 换计算内容，4 演示派发规模与 local_size 不匹配的后果。\n");
    window.run();

    glDeleteTextures(1, &image);
    return 0;
}
