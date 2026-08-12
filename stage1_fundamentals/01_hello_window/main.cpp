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
//   每节课都能直接复用 `gl::Window`，跳到真正的图形部分。
//
// 动手试试：
//   按 ESC 退出。拖动窗口边缘改变大小，观察视口随之变化。
// =============================================================================

#include "Window.h"

#include <cstdio>

int main() {
    gl::Window::Config cfg;
    cfg.title  = "L01 — Hello Window";
    cfg.width  = 1280;
    cfg.height = 720;
    gl::Window window(cfg);

    // 按 ESC 关闭窗口。
    window.setKeyCallback([](int key, int, int action, int) {
        if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS) {
            glfwSetWindowShouldClose(glfwGetCurrentContext(), GLFW_TRUE);
        }
    });

    // 设置一个明快的清屏颜色。
    window.setClearColor(0.2f, 0.3f, 0.4f, 1.0f);

    int frame = 0;
    window.setFrameCallback([&](float dt) {
        if (++frame % 60 == 0) {
            std::printf("frame=%d  dt=%.3fms  fps=%.1f\n",
                        frame, dt * 1000.0f, 1.0f / dt);
        }
    });

    window.run();
    return 0;
}
