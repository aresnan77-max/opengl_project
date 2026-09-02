#include "Debug.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <set>
#include <sstream>

namespace gfx {

// --- Source / type / severity 转字符串 --------------------------------------

static const char* sourceToString(GLenum source) {
    switch (source) {
        case GL_DEBUG_SOURCE_API:             return "API";
        case GL_DEBUG_SOURCE_WINDOW_SYSTEM:   return "WindowSystem";
        case GL_DEBUG_SOURCE_SHADER_COMPILER: return "ShaderCompiler";
        case GL_DEBUG_SOURCE_THIRD_PARTY:     return "ThirdParty";
        case GL_DEBUG_SOURCE_APPLICATION:     return "App";
        case GL_DEBUG_SOURCE_OTHER:           return "Other";
        default:                              return "?";
    }
}

static const char* typeToString(GLenum type) {
    switch (type) {
        case GL_DEBUG_TYPE_ERROR:               return "Error";
        case GL_DEBUG_TYPE_DEPRECATED_BEHAVIOR: return "Deprecated";
        case GL_DEBUG_TYPE_UNDEFINED_BEHAVIOR:  return "UB";
        case GL_DEBUG_TYPE_PERFORMANCE:         return "Perf";
        case GL_DEBUG_TYPE_PORTABILITY:         return "Portability";
        case GL_DEBUG_TYPE_MARKER:              return "Marker";
        case GL_DEBUG_TYPE_PUSH_GROUP:          return "PushGroup";
        case GL_DEBUG_TYPE_POP_GROUP:           return "PopGroup";
        case GL_DEBUG_TYPE_OTHER:               return "Other";
        default:                                return "?";
    }
}

static const char* severityToString(GLenum severity) {
    switch (severity) {
        case GL_DEBUG_SEVERITY_HIGH:         return "HIGH";
        case GL_DEBUG_SEVERITY_MEDIUM:       return "MED";
        case GL_DEBUG_SEVERITY_LOW:          return "LOW";
        case GL_DEBUG_SEVERITY_NOTIFICATION: return "NOTE";
        default:                             return "?";
    }
}

const char* enumToString(GLenum value) {
    switch (value) {
        case GL_NO_ERROR:                      return "GL_NO_ERROR";
        case GL_INVALID_ENUM:                  return "GL_INVALID_ENUM";
        case GL_INVALID_VALUE:                 return "GL_INVALID_VALUE";
        case GL_INVALID_OPERATION:             return "GL_INVALID_OPERATION";
        case GL_INVALID_FRAMEBUFFER_OPERATION: return "GL_INVALID_FRAMEBUFFER_OPERATION";
        case GL_OUT_OF_MEMORY:                 return "GL_OUT_OF_MEMORY";
        case GL_STACK_UNDERFLOW:               return "GL_STACK_UNDERFLOW";
        case GL_STACK_OVERFLOW:                return "GL_STACK_OVERFLOW";
        default: {
            // 兜底：把数值格式化为十六进制写入静态缓冲区。
            static thread_local char buf[32];
            std::snprintf(buf, sizeof(buf), "0x%04X", value);
            return buf;
        }
    }
}

// --- 调试回调 --------------------------------------------------------------

// 每当 OpenGL 内部出现错误（或只是值得注意的事）——非法枚举值、调用了
// 已废弃的接口、性能警告等——驱动就会自动调用这个函数。它在下面
// enableDebugOutput() 中通过 glDebugMessageCallback() 注册一次。与老式
// 做法（每次 GL 调用后手动调 glGetError()，见下方 clearErrors()）相比，
// 回调方式在错误发生的瞬间就带着完整上下文（是哪次绘制调用、出了什么
// 问题）报出来，不再需要你猜测众多调用中到底是哪一个出错。
void GLAPIENTRY debugMessageCallback(GLenum source,
                                     GLenum type,
                                     GLuint id,
                                     GLenum severity,
                                     GLsizei /*length*/,
                                     const GLchar* message,
                                     const void* /*userParam*/) {
    // 有意忽略的 ID（驱动噪音）。
    static const std::unordered_set<GLuint> kIgnoredIds = {
        131185,  // Buffer 对象详细信息（NV 驱动）
        131218,  // 着色器被重编译（NV 驱动）
        131204,  // 纹理状态使用了已废弃行为
    };
    if (kIgnoredIds.contains(id)) return;
    if (severity == GL_DEBUG_SEVERITY_NOTIFICATION) return;

    std::fprintf(stderr,
                 "[GL %s] src=%s type=%s id=%u: %s\n",
                 severityToString(severity),
                 sourceToString(source),
                 typeToString(type),
                 id,
                 message);
}

// 打开现代调试回调系统（GL_KHR_debug）。在创建 GL 上下文后立即调用一次
// ——此后每个 GL 错误/警告都会通过上面的 debugMessageCallback() 打印到
// stderr，无需在代码里到处撒 glGetError() 检查。
void enableDebugOutput(bool verbose) {
    if (!glfwExtensionSupported("GL_KHR_debug")) {
        std::fprintf(stderr, "[GL] KHR_debug not supported; skipping debug output.\n");
        return;
    }

    glEnable(GL_DEBUG_OUTPUT);
    // “同步”意味着回调在发起错误 GL 调用的同一个线程上立即触发，
    // 因此在 debugMessageCallback() 里设断点能看到导致错误的完整调用栈。
    glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    glDebugMessageCallback(gfx::debugMessageCallback, nullptr);

    // 先全部放行，再按需收紧到不含通知级。
    GLuint ids[] = {0};
    glDebugMessageControl(GL_DONT_CARE, GL_DONT_CARE, GL_DONT_CARE, 0, ids, GL_TRUE);
    if (!verbose) {
        // 通知级是低严重度的喋噪（如“buffer 已创建”），通常没什么用——
        // 除非打开 verbose 模式，否则静音它们。
        glDebugMessageControl(GL_DONT_CARE, GL_DONT_CARE, GL_DEBUG_SEVERITY_NOTIFICATION,
                              0, nullptr, GL_FALSE);
    }
}

// 调试分组可以给一段 GL 调用起名（如“阴影 pass”），让 RenderDoc、
// NSight 这类工具在抓帧时把它显示为可折叠的命名块，而不是一串平铺的
// 原始 GL 调用。
void pushDebugGroup(const std::string& name) {
    glPushDebugGroup(GL_DEBUG_SOURCE_APPLICATION, 0,
                     static_cast<GLsizei>(name.size()), name.c_str());
}

void popDebugGroup() { glPopDebugGroup(); }

// 给 GL 对象（纹理、缓冲、program……）附加人类可读的名字，这样图形
// 调试器里显示的是“AlbedoMap.png”，而不是“texture 17”这种费解的数字。
void labelObject(GLenum identifier, const std::string& name, GLuint object) {
    if (!glfwExtensionSupported("GL_KHR_debug")) return;
    glObjectLabel(identifier, object,
                  static_cast<GLsizei>(name.size()), name.c_str());
}

// 老式错误检查：抽干 glGetError() 的队列，逐条打印所有未处理的错误，
// 并附上触发检查的文件/行号/调用文本（见 Debug.h 中的 GL_CHECK 宏）。
// 主要作为上面 KHR_debug 回调不可用时的兜底手段。
bool clearErrors(const char* file, int line, const char* call) {
    bool had_error = false;
    GLenum err;
    while ((err = glGetError()) != GL_NO_ERROR) {
        had_error = true;
        std::fprintf(stderr, "[GL_CHECK] %s:%d  %s  -> %s\n",
                     file, line, call, enumToString(err));
    }
    return had_error;
}

// 打印驱动实际给出的 GPU 厂商/型号与 GL/GLSL 版本——方便确认拿到的
// 上下文版本与你请求的一致；由于各厂商驱动行为不同，提交 bug 报告时
// 也应附上这些信息。
void printContextInfo() {
    const GLubyte* vendor   = glGetString(GL_VENDOR);
    const GLubyte* renderer = glGetString(GL_RENDERER);
    const GLubyte* version  = glGetString(GL_VERSION);
    const GLubyte* glsl     = glGetString(GL_SHADING_LANGUAGE_VERSION);

    std::printf("============================================================\n");
    std::printf("GL Vendor:     %s\n", vendor   ? reinterpret_cast<const char*>(vendor)   : "?");
    std::printf("GL Renderer:   %s\n", renderer ? reinterpret_cast<const char*>(renderer) : "?");
    std::printf("GL Version:    %s\n", version  ? reinterpret_cast<const char*>(version)  : "?");
    std::printf("GLSL Version:  %s\n", glsl     ? reinterpret_cast<const char*>(glsl)     : "?");
    std::printf("============================================================\n");
}

}  // namespace gfx
