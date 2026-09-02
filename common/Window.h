#pragma once

#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include <functional>
#include <string>

namespace gfx {

/**
 * @class Window
 * @brief GLFW + OpenGL 上下文的轻量 RAII 封装。
 *
 * 拥有 GLFWwindow* 的所有权，并为每节课都需要的几类输入事件
 * （键盘/鼠标/滚轮/窗口缩放）提供回调钩子。保持小巧，避免每节课
 * 重复编写注册回调的样板代码。
 *
 * 生命周期：
 *   1. 构造函数：glfwInit、设置 GL 版本 hint、创建窗口、gladLoadGL。
 *   2. setCallbacks(...)：接入各课程自己的处理函数。
 *   3. run(frame)：主循环；每个垂直同步调用一次 `frame`。
 *   4. 析构函数：glfwTerminate。
 */
class Window {
public:
    using FrameCallback   = std::function<void(float /*dt*/)>;
    using KeyCallback     = std::function<void(int, int, int, int)>;
    using MouseMoveCallback = std::function<void(double, double)>;
    using ScrollCallback  = std::function<void(double, double)>;
    using ResizeCallback  = std::function<void(int, int)>;

    struct Config {
        std::string title    = "OpenGL Learn";
        int         width    = 1280;
        int         height   = 720;
        int         glMajor  = 4;   // 默认请求 4.6 core；课程可按需降低版本
        int         glMinor  = 6;
        bool        vsync    = true;
        bool        debugCtx = true;  // 启用 GL_KHR_debug 调试上下文
    };

    Window() : Window(Config{}) {}

    explicit Window(const Config& cfg);
    ~Window();

    Window(const Window&)            = delete;
    Window& operator=(const Window&) = delete;
    Window(Window&&)                 = delete;
    Window& operator=(Window&&)      = delete;

    /// 窗口应保持打开时返回 true。
    [[nodiscard]] bool shouldClose() const { return glfwWindowShouldClose(window_); }

    /// 交换前后缓冲 + 处理事件。每帧末尾调用。
    void swapBuffers() { glfwSwapBuffers(window_); }
    void pollEvents()  { glfwPollEvents(); }

    /// 设置每帧清屏使用的颜色。
    void setClearColor(float r, float g, float b, float a = 1.0f);

    /// 绑定一个每帧调用的函数，参数为帧间隔秒数（delta time）。
    void setFrameCallback(FrameCallback cb) { frame_cb_ = std::move(cb); }

    /// 可选的输入事件处理回调。
    void setKeyCallback(KeyCallback cb)           { key_cb_     = std::move(cb); }
    void setMouseMoveCallback(MouseMoveCallback cb){ mouse_cb_  = std::move(cb); }
    void setScrollCallback(ScrollCallback cb)     { scroll_cb_  = std::move(cb); }
    void setResizeCallback(ResizeCallback cb)     { resize_cb_  = std::move(cb); }

    /// 运行主循环，直到 `shouldClose()` 为 true。
    void run();

    /// 直接访问底层 GLFWwindow（很少需要）。
    [[nodiscard]] GLFWwindow* handle() const { return window_; }

    [[nodiscard]] int width()  const { return width_; }
    [[nodiscard]] int height() const { return height_; }
    [[nodiscard]] float aspect() const {
        return height_ == 0 ? 1.0f : static_cast<float>(width_) / height_;
    }

    /// @key（GLFW_KEY_* 常量）被按住期间返回 true。
    [[nodiscard]] bool isKeyDown(int key) const;

    /// 隐藏/锁定光标——FPS 相机常用。
    void setCursorMode(int mode) { glfwSetInputMode(window_, GLFW_CURSOR, mode); }

private:
    static void keyCallback_(GLFWwindow*, int, int, int, int);
    static void mouseMoveCallback_(GLFWwindow*, double, double);
    static void scrollCallback_(GLFWwindow*, double, double);
    static void resizeCallback_(GLFWwindow*, int, int);

    GLFWwindow* window_  = nullptr;
    int         width_   = 0;
    int         height_  = 0;
    float       clear_[4]{0.1f, 0.1f, 0.12f, 1.0f};

    FrameCallback       frame_cb_;
    KeyCallback         key_cb_;
    MouseMoveCallback   mouse_cb_;
    ScrollCallback      scroll_cb_;
    ResizeCallback      resize_cb_;
};

}  // namespace gfx
