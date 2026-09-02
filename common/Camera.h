#pragma once

#include <glad/gl.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <array>

namespace gfx {

/**
 * @class Camera
 * @brief 第一人称/环绕相机，产出 view 与 projection 矩阵。
 *
 * 两种移动模式：
 *   - Fly（飞行）：WASD + 鼠标视角，经典 FPS 操控。俯仰角（pitch）
 *     有上下限以避免万向锁翻转；偏航角（yaw）可自由环绕。
 *   - Orbit（环绕）：相机绕一个目标点旋转，yaw/pitch 决定观察点位置。
 *
 * 投影为可配置 FOV/宽高比/近远平面的透视投影。
 * `processKeyboard` 按帧间隔推进相机；`processMouse` 和 `processScroll`
 * 根据输入更新朝向/缩放。
 *
 * 矩阵在访问时才惰性重算，因此调用者可以每帧随意设置位置和 yaw/pitch，
 * 只有真正上传着色器时才付出矩阵计算的代价。
 */
class Camera {
public:
    /// 移动方向位掩码，每帧根据输入组合设置。
    /// 位标志”（bitmask）模式：用一个整数的每一个二进制位，各存一个开关
    /// 1u << n 就是把数字 1 左移 n 位，得到 2 的 n 次方
    /// u 后缀 = 声明这个字面量是 unsigned（无符号） 类型
    enum Movement : unsigned int {
        None    = 0,
        Forward = 1u << 0,
        Back    = 1u << 1,
        Left    = 1u << 2,
        Right   = 1u << 3,
        Up      = 1u << 5,
        Down    = 1u << 6,
    };

    friend constexpr Movement operator|(Movement a, Movement b) {
        return static_cast<Movement>(static_cast<unsigned int>(a) | static_cast<unsigned int>(b));
    }
    friend constexpr Movement operator|=(Movement& a, Movement b) {
        a = a | b;
        return a;
    }

    enum class Mode { Fly, Orbit };

    Camera(glm::vec3 position = {0.0f, 0.0f, 3.0f},
           glm::vec3 up        = {0.0f, 1.0f, 0.0f},
           float yaw           = -90.0f,
           float pitch         = 0.0f);

    /// 按 @movement 位掩码与帧间隔 dt 推进相机。
    void processKeyboard(Movement movement, float dt);

    /// 应用鼠标移动（自上一帧以来的像素位移）。
    void processMouse(float xoffset, float yoffset, bool constrainPitch = true);

    /// 应用滚轮输入进行缩放（FOV）。
    void processScroll(float yoffset);

    /// 根据 yaw/pitch 重算 front/right/up 向量。
    void updateVectors();
    // 属性：返回值不能扔
    [[nodiscard]] glm::mat4 viewMatrix() const;
    [[nodiscard]] glm::mat4 projectionMatrix(float aspect) const;
    [[nodiscard]] glm::mat4 viewProjectionMatrix(float aspect) const {
        return projectionMatrix(aspect) * viewMatrix();
    }

    // --- 配置项 ------------------------------------------------------------

    void setMode(Mode m) { mode_ = m; }
    void setTarget(const glm::vec3& t) { target_ = t; }
    void setOrbitDistance(float d) { orbitDistance_ = d; }
    void setFov(float fov) { fov_ = fov; }
    void setNearFar(float n, float f) { near_ = n; far_ = f; }
    void setMovementSpeed(float s) { movementSpeed_ = s; }
    void setMouseSensitivity(float s) { mouseSensitivity_ = s; }

    [[nodiscard]] Mode       mode() const { return mode_; }
    [[nodiscard]] glm::vec3  position() const { return position_; }
    [[nodiscard]] glm::vec3  front() const { return front_; }
    [[nodiscard]] glm::vec3  up() const { return up_; }
    [[nodiscard]] glm::vec3  right() const { return right_; }
    [[nodiscard]] float      fov() const { return fov_; }
    [[nodiscard]] float      near() const { return near_; }
    [[nodiscard]] float      far() const { return far_; }

private:
    Mode      mode_           = Mode::Fly;
    glm::vec3 position_       {};
    glm::vec3 worldUp_        {0.0f, 1.0f, 0.0f};
    glm::vec3 front_          {0.0f, 0.0f, -1.0f};
    glm::vec3 up_             {};
    glm::vec3 right_          {};

    // 欧拉角（单位：度）。
    float yaw_    = -90.0f;
    float pitch_  = 0.0f;

    // 相机参数。
    float movementSpeed_      = 5.0f;
    float mouseSensitivity_   = 0.1f;
    float fov_                = 45.0f;
    float near_               = 0.1f;
    float far_                = 100.0f;

    // Orbit 环绕模式。
    glm::vec3 target_         {0.0f, 0.0f, 0.0f};
    float orbitDistance_      = 5.0f;
};

}  // namespace gfx
