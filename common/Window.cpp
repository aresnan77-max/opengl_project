#include "Window.h"
#include "Debug.h"

#include <cstdio>

namespace gfx {

// 一组“跳板”桩函数：把 GLFW 的静态回调转发到每个实例自己的
// std::function 成员上。我们把 Window* 藏进 GLFW 的用户指针（user
// pointer），静态回调再把它取回来。这个模式让每节课只需覆盖自己
// 关心的回调。
//
// 为什么需要这层间接：GLFW 的 C API 只接受普通函数指针作为回调
// （如 `void(*)(GLFWwindow*, int, int)`），它不能携带任何状态——
// 所以不能是有捕获的 lambda，也不能是非静态成员函数。
// glfwSetWindowUserPointer() 能为每个窗口存一个任意 void*；下面的
// keyCallback_() 等函数把它取出、转回 `Window*`，再转发到该实例的
// std::function 成员（key_cb_ 等）——而 std::function 是可以捕获
// 课程 main.cpp 所需的任意状态的。

Window::Window(const Config& cfg) : width_(cfg.width), height_(cfg.height) {
    if (!glfwInit()) {
        std::fprintf(stderr, "Failed to initialize GLFW.\n");
        std::exit(EXIT_FAILURE);
    }

    // 必须在创建窗口*之前*指定 GL 版本/profile——GLFW 会把这些 hint
    // 固化进它创建的上下文，事后无法更改。Core profile 移除了老旧的
    // 固定管线 OpenGL，只保留这些课程使用的现代着色器 API。
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, cfg.glMajor);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, cfg.glMinor);
    glfwWindowHint(GLFW_OPENGL_PROFILE,        GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);   // macOS 必须加这一行
    if (cfg.debugCtx) {
        glfwWindowHint(GLFW_OPENGL_DEBUG_CONTEXT, GLFW_TRUE);
    }
    // 默认请求 24 位深度缓冲 + 8 位模板缓冲。
    glfwWindowHint(GLFW_DEPTH_BITS, 24);
    glfwWindowHint(GLFW_STENCIL_BITS, 8);

    window_ = glfwCreateWindow(cfg.width, cfg.height, cfg.title.c_str(), nullptr, nullptr);
    if (!window_) {
        std::fprintf(stderr, "Failed to create GLFW window.\n");
        glfwTerminate();
        std::exit(EXIT_FAILURE);
    }

    // “置为当前上下文”告诉 GL 后续的 gl* 调用作用于哪个窗口——
    // 任何 gl* 函数调用或 GLAD 加载之前都必须先完成这一步。
    glfwMakeContextCurrent(window_);
    glfwSetWindowUserPointer(window_, this);

    // 接上“静态函数 → 实例成员”的跳板。
    glfwSetKeyCallback(window_,         &Window::keyCallback_);
    glfwSetCursorPosCallback(window_,  &Window::mouseMoveCallback_);
    glfwSetScrollCallback(window_,     &Window::scrollCallback_);
    glfwSetFramebufferSizeCallback(window_, &Window::resizeCallback_);

    // 通过 GLAD 加载 GL 函数指针。
    // GLFW 只负责创建 OpenGL *上下文*；真正的 gl* 函数指针
    // （glDrawArrays、glBindTexture……）还需要按平台/驱动逐个查询。
    // GLAD 在这里完成查询，查询方式是借助 GLFW 的 glfwGetProcAddress
    // 获取每个函数的地址。
    int version = gladLoadGL(glfwGetProcAddress);
    if (version == 0) {
        std::fprintf(stderr, "Failed to initialize GLAD.\n");
        glfwTerminate();
        std::exit(EXIT_FAILURE);
    }

    if (cfg.vsync) glfwSwapInterval(1);

    glEnable(GL_DEPTH_TEST);
    gfx::enableDebugOutput(/*verbose=*/false);
    gfx::printContextInfo();
}

Window::~Window() {
    if (window_) glfwDestroyWindow(window_);
    glfwTerminate();
}

void Window::setClearColor(float r, float g, float b, float a) {
    clear_[0] = r; clear_[1] = g; clear_[2] = b; clear_[3] = a;
}

bool Window::isKeyDown(int key) const {
    return glfwGetKey(window_, key) == GLFW_PRESS;
}

// 主循环：清屏 → 调用课程的逐帧回调（真正的绘制都发生在那里）→
// 交换前后缓冲并处理 OS/输入事件。`dt`（delta time，单位秒）会传给
// 帧回调，使移动/动画速度不随机器渲染帧率的快慢而变化。
void Window::run() {
    double last = glfwGetTime();
    while (!shouldClose()) {
        double now = glfwGetTime();
        float  dt  = static_cast<float>(now - last);
        last = now;

        glClearColor(clear_[0], clear_[1], clear_[2], clear_[3]);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        if (frame_cb_) frame_cb_(dt);

        swapBuffers();
        pollEvents();
    }
}

// --- 静态跳板函数 ----------------------------------------------------------
// 每个函数都满足 GLFW 要求的普通函数指针签名，从构造函数存下的用户指针
// 里取回 `this`，若课程注册了对应的 std::function 成员就转发过去。

void Window::keyCallback_(GLFWwindow* w, int k, int s, int a, int m) {
    auto* self = static_cast<Window*>(glfwGetWindowUserPointer(w));
    if (self && self->key_cb_) self->key_cb_(k, s, a, m);
}

void Window::mouseMoveCallback_(GLFWwindow* w, double x, double y) {
    auto* self = static_cast<Window*>(glfwGetWindowUserPointer(w));
    if (self && self->mouse_cb_) self->mouse_cb_(x, y);
}

void Window::scrollCallback_(GLFWwindow* w, double dx, double dy) {
    auto* self = static_cast<Window*>(glfwGetWindowUserPointer(w));
    if (self && self->scroll_cb_) self->scroll_cb_(dx, dy);
}

void Window::resizeCallback_(GLFWwindow* w, int width, int height) {
    auto* self = static_cast<Window*>(glfwGetWindowUserPointer(w));
    if (!self) return;
    self->width_  = width;
    self->height_ = height;
    // 视口（viewport）告诉 GL 渲染到窗口的哪个像素矩形——窗口缩放时
    // 必须更新它，否则画面会按旧尺寸被拉伸/裁剪。
    glViewport(0, 0, width, height);
    if (self->resize_cb_) self->resize_cb_(width, height);
}

}  // namespace gfx
