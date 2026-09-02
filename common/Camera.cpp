#include "Camera.h"

#include <cmath>

namespace gfx {

Camera::Camera(glm::vec3 position, glm::vec3 up, float yaw, float pitch)
    : position_(position), worldUp_(up), yaw_(yaw), pitch_(pitch) {
    updateVectors();
}

// 根据 yaw 和 pitch 重算相机的 front/right/up 基向量。
// yaw/pitch 是球坐标角度（单位度），描述单位球面上的一个方向：yaw 绕
// 竖直（Y）轴旋转，pitch 上下俯仰。这与球坐标转笛卡尔坐标 (x,y,z) 是
// 同一套三角关系——cos(pitch) 给出方向在水平 XZ 平面上“投影”的长度，
// sin(pitch) 给出它在 Y 方向的高度。
void Camera::updateVectors() {
    if (mode_ == Mode::Orbit) {
        // 由绕目标点的 yaw/pitch 推导 front。
        float r = std::cos(glm::radians(pitch_));
        front_ = glm::normalize(glm::vec3(
            r * std::cos(glm::radians(yaw_)),
            std::sin(glm::radians(pitch_)),
            r * std::sin(glm::radians(yaw_))
        ));
        // 环绕模式下相机不能自由移动——它始终距离固定目标
        // `orbitDistance_` 远，并直视目标。因此不直接移动 position_，
        // 而是把它重算为“目标点减去（front 方向 × 距离）”，即沿着
        // 视线方向从目标点向后退。
        position_ = target_ - front_ * orbitDistance_;
    } else {
        // 飞行模式：直接由 yaw/pitch 推导 front。
        float r = std::cos(glm::radians(pitch_));
        front_ = glm::normalize(glm::vec3(
            r * std::cos(glm::radians(yaw_)),
            std::sin(glm::radians(pitch_)),
            r * std::sin(glm::radians(yaw_))
        ));
    }
    // 用叉积构造标准相机基：right = front × worldUp 得到一个同时垂直于
    // 两者的向量（指向相机右侧）；然后 up = right × front 重新推出一个
    // 真正垂直于 front 的“上”——即使 front 与 worldUp 不平行（例如大幅
    // 俯视时）也成立。正是这一步保证画面不会向侧面翻滚倾斜。
    right_ = glm::normalize(glm::cross(front_, worldUp_));
    up_    = glm::normalize(glm::cross(right_, front_));
}

// WASD 式移动。飞行模式下沿相机自身的基向量直接平移（所以“前进”永远
// 指“你当前注视的方向”，而不是世界坐标 +Z）。环绕模式没有自由平移——
// Forward/Back 通过缩小/增大 orbitDistance_ 让相机靠近/远离固定目标。
void Camera::processKeyboard(Movement movement, float dt) {
    float velocity = movementSpeed_ * dt;
    if (mode_ == Mode::Fly) {
        if (movement & Forward) position_ += front_ * velocity;
        if (movement & Back)    position_ -= front_ * velocity;
        if (movement & Right)   position_ += right_ * velocity;
        if (movement & Left)    position_ -= right_ * velocity;
        if (movement & Up)      position_ += worldUp_ * velocity;
        if (movement & Down)    position_ -= worldUp_ * velocity;
    } else {
        // 环绕：滚轮缩放；鼠标拖拽旋转。键盘可用于平移。
        if (movement & Forward) { orbitDistance_ -= velocity; if (orbitDistance_ < 0.5f) orbitDistance_ = 0.5f; }
        if (movement & Back)    { orbitDistance_ += velocity; }
    }
}

// 鼠标视角：原始鼠标位移（xoffset/yoffset，单位像素）乘以
// mouseSensitivity_ 缩小后变成 yaw/pitch 的变化量，避免轻微一动
// 视角就疯狂旋转。
void Camera::processMouse(float xoffset, float yoffset, bool constrainPitch) {
    xoffset *= mouseSensitivity_;
    yoffset *= mouseSensitivity_;

    yaw_   += xoffset;
    pitch_ += yoffset;

    if (constrainPitch) {
        // 限制在略小于 ±90° 处——恰好 90° 时 front 向量笔直朝上/下，
        // yaw 会退化（万向锁：此时改变 yaw 不再产生可见的旋转），
        // 所以我们在到达之前就停住。
        if (pitch_ >  89.0f) pitch_ =  89.0f;
        if (pitch_ < -89.0f) pitch_ = -89.0f;
    }
    updateVectors();
}

// 鼠标滚轮：飞行模式下收窄/放宽视场角 FOV（FPS 相机常见的“变焦”手感）；
// 环绕模式下则拉近/拉远相机与目标的距离，像真实的环绕相机变焦。
void Camera::processScroll(float yoffset) {
    if (mode_ == Mode::Fly) {
        fov_ -= yoffset;
        if (fov_ < 1.0f)  fov_ = 1.0f;
        if (fov_ > 90.0f) fov_ = 90.0f;
    } else {
        orbitDistance_ -= yoffset;
        if (orbitDistance_ < 0.5f) orbitDistance_ = 0.5f;
        updateVectors();
    }
}

// view 矩阵把世界坐标变换到相机空间（相机位于原点，朝 -Z 方向看）。
// glm::lookAt 由观察点位置、注视目标和“上方向”提示构建该矩阵。
glm::mat4 Camera::viewMatrix() const {
    if (mode_ == Mode::Orbit) {
        return glm::lookAt(position_, target_, worldUp_);
    }
    return glm::lookAt(position_, position_ + front_, up_);
}

// projection 矩阵加入透视效果（近大远小），并把相机的视锥体映射到
// GL 的归一化设备坐标（NDC）。
glm::mat4 Camera::projectionMatrix(float aspect) const {
    return glm::perspective(glm::radians(fov_), aspect, near_, far_);
}

}  // namespace gfx

//实际所谓的摄像机，就是两个矩阵加上一堆操作逻辑