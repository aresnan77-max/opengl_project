#pragma once

#include <glad/gl.h>
#include <glm/glm.hpp>

#include <string>
#include <unordered_map>
#include <unordered_set>

/**
 * @file Debug.h
 * @brief OpenGL 调试回调、错误检查宏与帧分析工具。
 *
 * 这些辅助工具让每节课都能：
 *   - 启用 GL_KHR_debug 输出（现代的、信息更详细的错误上报途径）；
 *   - 用 GL_CHECK() 包裹调用，自动做 glGetError 并附上行号信息；
 *   - 压入/弹出调试分组，让 RenderDoc/Nsight 显示可读的调用轨迹。
 *
 * 函数刻意保持朴素的 C 风格签名，以便 GL 驱动能按约定的调用约定
 * 通过函数指针回调它们。
 */

namespace gfx {

/// GL 调试消息字符串的最大长度（规范保证的最小值为 1024）。
inline constexpr int kMaxDebugMessageLength = 1024;

/**
 * @brief 启用 KHR_debug 输出并接好回调。
 *
 * @param verbose  为 true 时连通知级消息（GL_DEBUG_SEVERITY_NOTIFICATION）
 *                 也一并输出；为 false 时只转发警告/错误。
 *
 * 在 `gladLoaderLoadGL` / `gladLoadGL(glfwGetProcAddress)` 之后调用一次。
 * 在不支持 GL 4.3 / KHR_debug 的驱动上会静默退化为空操作。
 */
void enableDebugOutput(bool verbose = false);

/**
 * @brief 注册给 `glDebugMessageCallback` 的回调函数本体。
 *
 * 函数签名由规范固定，请勿修改参数名与类型。
 */
void GLAPIENTRY debugMessageCallback(GLenum source,
                                     GLenum type,
                                     GLuint id,
                                     GLenum severity,
                                     GLsizei length,
                                     const GLchar* message,
                                     const void* userParam);

/**
 * @brief 向 GL 命令流压入一个具名调试分组。
 *
 * `pushDebugGroup` 与 `popDebugGroup` 之间的所有调用，在任何现代图形
 * 调试器中都会被折叠为一个有名字的区域。
 */
void pushDebugGroup(const std::string& name);
void popDebugGroup();

/**
 * @brief 给对象（纹理、缓冲、VAO……）起名，让调试器显示可读名称。
 *
 * @param identifier  如 GL_TEXTURE、GL_BUFFER、GL_VERTEX_ARRAY
 * @param name        人类可读的标签
 * @param object      GL 句柄
 */
void labelObject(GLenum identifier, const std::string& name, GLuint object);

/**
 * @brief 清空残留的 GL 错误并连带调用位置一起报告。
 * @return 存在错误时返回 true。
 */
bool clearErrors(const char* file, int line, const char* call);

/**
 * @brief 打印当前 GL 厂商/渲染器/版本以及可用扩展（去重并排序）。
 *        启动时调用可确认实际拿到的是哪个上下文。
 */
void printContextInfo();

/// 把 GLenum 值转为可读字符串，用于错误信息。
const char* enumToString(GLenum value);

}  // namespace gfx

/// 在 @call 之后检查 GL 错误。用宏才能捕获 __FILE__/__LINE__。
#define GL_CHECK(call)                                                  \
    do {                                                                \
        gfx::clearErrors(__FILE__, __LINE__, #call);                     \
        call;                                                           \
        gfx::clearErrors(__FILE__, __LINE__, #call);                     \
    } while (0)

/// 带返回值的变体：返回 @call 的结果，同时仍检查 GL 状态。
#define GL_CHECK_R(call)                                                \
    [&]() {                                                             \
        gfx::clearErrors(__FILE__, __LINE__, #call);                     \
        auto _result = (call);                                          \
        gfx::clearErrors(__FILE__, __LINE__, #call);                     \
        return _result;                                                 \
    }()

/// 断言没有发生 GL 错误；否则记录日志并在调试模式中断。
#define GL_ASSERT(call)                                                 \
    do {                                                                \
        call;                                                           \
        if (!gfx::clearErrors(__FILE__, __LINE__, #call)) {              \
            __debugbreak();                                             \
        }                                                               \
    } while (0)
