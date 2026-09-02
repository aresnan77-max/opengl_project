// =============================================================================
// 第 01 课 — 你好，窗口
// =============================================================================
//
// 学习目标：
//   * 初始化 GLFW，创建带核心模式（core-profile）OpenGL 上下文的窗口。
//   * 用 GLAD 加载 OpenGL 函数指针。
//   * 编写渲染循环：清屏 → 交换缓冲 → 轮询事件。
//   * 响应输入（ESC 退出）与帧缓冲缩放（glViewport）。
//
// 为什么重要：
//   OpenGL 的一切都建立在有效上下文之上。把这里的样板代码做对，之后的
//   每节课都能直接复用 `gfx::Window`，跳到真正的图形部分。
//
// 动手试试：
//   按 ESC 退出。拖动窗口边缘改变大小，观察视口随之变化。
// =============================================================================

#include "Window.h"

#include <cstdio>

int main() {
    gfx::Window::Config cfg;
    cfg.title  = "L01 — Hello Window";
    cfg.width  = 1280;
    cfg.height = 720;
    gfx::Window window(cfg);

    /*在 C++ 中，函数参数可以只写类型而不写变量名。这表示：“我承认这个位置有参数传进来，但我不需要使用它，所以懒得给它起名字”
     * []（空捕获）：表示不捕获任何外部变量
     * [&]（引用捕获）：表示以引用方式捕获所有外部变量
     */

    // 按 ESC 关闭窗口。
    window.setKeyCallback([](int key, int, int action, int) {
        if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS) {
            glfwSetWindowShouldClose(glfwGetCurrentContext(), GLFW_TRUE);
        }
    });

    // 设置一个明快的清屏颜色。
    window.setClearColor(0.2f, 0.3f, 0.4f, 1.0f);

    int frame = 0;

    //dt（Delta Time）：指上一帧到这一帧所经过的时间，单位是秒
    window.setFrameCallback([&](float dt) {
        if (++frame % 60 == 0) {
            std::printf("frame=%d  dt=%.3fms  fps=%.1f\n",
                        frame, dt * 1000.0f, 1.0f / dt);
        }
    });

    window.run();
    return 0;
}

/* 这种捕获一定会产生闭包（Closure）
 * 在 C++ 中，Lambda 表达式就是闭包类型（Closure Type），而闭包（Closure Object）是它的运行时实例。
 * 只要你在 Lambda 的 [] 里写了任何捕获列表，编译器就会生成一个隐藏的类（含成员变量），
 * 并把捕获的外部变量存进去——这个“函数 + 捕获的环境变量”的组合，就是标准的闭包。
 * -----------------------------------------------------------------------------------------------
 * [=] —— 按值捕获 我在 Lambda 里用的所有外部变量，请全部复制一份副本存进闭包里
 * [&] —- 按引用捕获 我将在 Lambda 函数体内用到外部的局部变量，请全部通过引用传进来
 * [this] —— 捕获当前对象的指针 让 Lambda 内部可以访问该对象的成员变量和成员函数
 *
 * 你可能听过 JavaScript 或 Python 中的闭包——它们（通常）是堆分配的、可延时的。
 * 而 C++ 的闭包是栈上的对象（除非你用 std::function 包装并拷贝到堆上）
 *
 */