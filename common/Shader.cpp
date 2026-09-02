#include "Shader.h"
#include "Debug.h"

#include <sys/stat.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

namespace {

/// 把整个文件读入字符串。失败时返回空字符串。
std::string readFile(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        std::fprintf(stderr, "[Shader] Cannot open file: %s\n", path.c_str());
        return {};
    }
    std::stringstream ss;
    ss << file.rdbuf();
    return ss.str();
}

/// 获取文件的修改时间（mtime）。文件不存在时返回 0。
/// 热重载用它回答“这个 .glsl 文件自上次检查以来变过吗？”，
/// 避免每帧都重读整个文件再算哈希。
long long fileMtime(const std::string& path) {
    struct stat st {};
    if (stat(path.c_str(), &st) != 0) return 0;
    return static_cast<long long>(st.st_mtime);
}

/// 从 GLSL 源码文本编译单个着色器阶段（顶点/片元/几何……）。
/// 返回 GL shader 对象句柄；失败返回 0。
///
/// 一个完整的着色器*程序*（下面的 Shader 类）由若干个这样的阶段对象
/// 链接而成——本函数只孤立地编译其中一个阶段，大致相当于把一个 .cpp
/// 编译成一个 .o 文件。
GLuint compileStage(GLenum type, const std::string& source, const std::string& debugName) {
    if (source.empty()) return 0;

    const char* src = source.c_str();
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &src, nullptr);
    glCompileShader(shader);

    GLint ok = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        // 编译失败——向驱动索取人类可读的错误日志。GL_INFO_LOG_LENGTH
        // 先告诉我们需要分配多大的缓冲区，再去真正取回日志文本。
        GLint logLen = 0;
        glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &logLen);
        std::string log(logLen > 1 ? logLen : 1, '\0');
        glGetShaderInfoLog(shader, logLen, nullptr, log.data());

        std::fprintf(stderr, "[Shader] Compile error in %s:\n%s\n",
                     debugName.c_str(), log.c_str());

        // 连同行号打印源码，方便调试——GLSL 编译器报错会引用行号，
        // 源码和行号一起输出就能立刻找到出错的那一行。
        std::istringstream iss(source);
        std::string line;
        int lineNo = 1;
        while (std::getline(iss, line)) {
            std::fprintf(stderr, "%4d| %s\n", lineNo++, line.c_str());
        }

        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

}  // namespace

namespace gfx {

Shader::Shader(const std::string& vertexPath,
               const std::string& fragmentPath,
               const std::string& geometryPath,
               const std::string& tessCtrlPath,
               const std::string& tessEvalPath)
    : vertPath_(vertexPath),
      fragPath_(fragmentPath),
      geomPath_(geometryPath),
      tescPath_(tessCtrlPath),
      tesePath_(tessEvalPath) {
    name_ = vertexPath.substr(vertexPath.find_last_of("/\\") + 1);

    std::string vsrc = readFile(vertexPath);
    std::string fsrc = readFile(fragmentPath);
    std::string gsrc = geomPath_.empty()  ? "" : readFile(geomPath_);
    std::string tcsrc= tescPath_.empty()  ? "" : readFile(tescPath_);
    std::string tesrc= tesePath_.empty()  ? "" : readFile(tesePath_);

    compileAndLink(vsrc, fsrc, gsrc, tcsrc, tesrc);
}

Shader::Shader(const std::string& name,
               const char* vertexSource,
               const char* fragmentSource,
               const char* geometrySource)
    : name_(name) {
    compileAndLink(vertexSource ? vertexSource : "",
                   fragmentSource ? fragmentSource : "",
                   geometrySource ? geometrySource : "",
                   "", "");
}

Shader Shader::computeFromFile(const std::string& computePath) {
    Shader s;
    s.compPath_ = computePath;
    s.name_     = computePath.substr(computePath.find_last_of("/\\") + 1);
    s.compileComputeAndLink(readFile(computePath));
    return s;
}

Shader::~Shader() {
    if (id_) glDeleteProgram(id_);
}

Shader::Shader(Shader&& o) noexcept { *this = std::move(o); }
Shader& Shader::operator=(Shader&& o) noexcept {
    if (this != &o) {
        if (id_) glDeleteProgram(id_);
        id_             = o.id_;
        name_           = std::move(o.name_);
        vertPath_       = std::move(o.vertPath_);
        fragPath_       = std::move(o.fragPath_);
        geomPath_       = std::move(o.geomPath_);
        tescPath_       = std::move(o.tescPath_);
        tesePath_       = std::move(o.tesePath_);
        compPath_       = std::move(o.compPath_);
        lastSeenMtime_  = o.lastSeenMtime_;
        uniform_cache_  = std::move(o.uniform_cache_);
        o.id_           = 0;
    }
    return *this;
}

// 编译所有给定的阶段并链接为一个 GL program。这是两个构造函数与热重载
// 共用的实现——正因为它被多处复用，才单独抽成函数而不是内联进构造函数。
bool Shader::compileAndLink(const std::string& vsrc, const std::string& fsrc,
                            const std::string& gsrc, const std::string& tcsrc,
                            const std::string& tesrc) {
    // 把当前正在使用的旧 program（若有）保留到新 program 成功链接为止，
    // 这样热重载失败时 id_ 不会指向一个半成品或已删除的程序——
    // 应用继续用上一份完好的着色器渲染，而不是直接崩溃。
    GLuint old = id_;
    id_ = 0;

    GLuint vs = compileStage(GL_VERTEX_SHADER,          vsrc,  name_ + ".vert");
    GLuint fs = compileStage(GL_FRAGMENT_SHADER,        fsrc,  name_ + ".frag");
    GLuint gs = gsrc.empty()  ? 0 : compileStage(GL_GEOMETRY_SHADER,         gsrc,  name_ + ".geom");
    GLuint tcs= tcsrc.empty() ? 0 : compileStage(GL_TESS_CONTROL_SHADER,     tcsrc, name_ + ".tesc");
    GLuint tes= tesrc.empty() ? 0 : compileStage(GL_TESS_EVALUATION_SHADER,  tesrc, name_ + ".tese");

    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        if (gs)  glDeleteShader(gs);
        if (tcs) glDeleteShader(tcs);
        if (tes) glDeleteShader(tes);
        id_ = old;  // 编译失败：把旧 program 还回去，继续用它渲染。
        return false;
    }

    GLuint program = glCreateProgram();
    glAttachShader(program, vs);
    glAttachShader(program, fs);
    if (gs)  glAttachShader(program, gs);
    if (tcs) glAttachShader(program, tcs);
    if (tes) glAttachShader(program, tes);

    glLinkProgram(program);

    GLint ok = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (!ok) {
        GLint logLen = 0;
        glGetProgramiv(program, GL_INFO_LOG_LENGTH, &logLen);
        std::string log(logLen > 1 ? logLen : 1, '\0');
        glGetProgramInfoLog(program, logLen, nullptr, log.data());
        std::fprintf(stderr, "[Shader] Link error in %s:\n%s\n",
                     name_.c_str(), log.c_str());
        glDeleteProgram(program);
        glDeleteShader(vs);
        glDeleteShader(fs);
        if (gs)  glDeleteShader(gs);
        if (tcs) glDeleteShader(tcs);
        if (tes) glDeleteShader(tes);
        id_ = old;  // 链接失败：同样回退到旧 program。
        return false;
    }

    glDeleteShader(vs);
    glDeleteShader(fs);
    if (gs)  glDeleteShader(gs);
    if (tcs) glDeleteShader(tcs);
    if (tes) glDeleteShader(tes);

    // 换上新 program，并使 uniform 缓存失效（重新链接后位置可能变化）。
    if (old) glDeleteProgram(old);
    id_ = program;
    uniform_cache_.clear();
    return true;
}

// 计算着色器自成一个 program：只有一个 GL_COMPUTE_SHADER 阶段，不能与
// 顶点/片元阶段混链。失败时同样回退到旧 program。
bool Shader::compileComputeAndLink(const std::string& csrc) {
    GLuint old = id_;
    id_ = 0;

    GLuint cs = compileStage(GL_COMPUTE_SHADER, csrc, name_ + ".comp");
    if (!cs) {
        id_ = old;
        return false;
    }

    GLuint program = glCreateProgram();
    glAttachShader(program, cs);
    glLinkProgram(program);

    GLint ok = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (!ok) {
        GLint logLen = 0;
        glGetProgramiv(program, GL_INFO_LOG_LENGTH, &logLen);
        std::string log(logLen > 1 ? logLen : 1, '\0');
        glGetProgramInfoLog(program, logLen, nullptr, log.data());
        std::fprintf(stderr, "[Shader] Link error in %s:\n%s\n",
                     name_.c_str(), log.c_str());
        glDeleteProgram(program);
        glDeleteShader(cs);
        id_ = old;
        return false;
    }

    glDeleteShader(cs);
    if (old) glDeleteProgram(old);
    id_ = program;
    uniform_cache_.clear();
    return true;
}

// 工作组派发。注意：计算着色器的写入对后续读取并非自动可见，
// 调用方需自己插 glMemoryBarrier() —— 这一步故意不封装，因为屏障位
// 与屏障位置正是 Stage 7 要讲的重点。
void Shader::dispatch(GLuint groupsX, GLuint groupsY, GLuint groupsZ) const {
    glDispatchCompute(groupsX, groupsY, groupsZ);
}

// glGetUniformLocation() 每次调用都要在驱动内部做一次按名查找，若每帧
// 对每个 uniform 都调用，开销出乎意料地大。由于同一个已链接 program 中
// uniform 的位置从不改变，我们只查一次并缓存结果——下面所有 setFloat/
// setMat4 等调用都走缓存，不再反复询问驱动。
GLint Shader::location(const std::string& name) const {
    if (auto it = uniform_cache_.find(name); it != uniform_cache_.end()) {
        return it->second;
    }
    GLint loc = glGetUniformLocation(id_, name.c_str());
    uniform_cache_[name] = loc;
    if (loc == -1) {
        std::fprintf(stderr, "[Shader] uniform '%s' not found in %s\n",
                     name.c_str(), name_.c_str());
    }
    return loc;
}

void Shader::setBool (const std::string& n, bool v)         const { glUniform1i(location(n), v ? 1 : 0); }
void Shader::setInt  (const std::string& n, int v)          const { glUniform1i(location(n), v); }
void Shader::setUint (const std::string& n, unsigned int v) const { glUniform1ui(location(n), v); }
void Shader::setFloat(const std::string& n, float v)        const { glUniform1f(location(n), v); }

void Shader::setVec2 (const std::string& n, const glm::vec2& v) const { glUniform2fv(location(n), 1, glm::value_ptr(v)); }
void Shader::setVec3 (const std::string& n, const glm::vec3& v) const { glUniform3fv(location(n), 1, glm::value_ptr(v)); }
void Shader::setVec4 (const std::string& n, const glm::vec4& v) const { glUniform4fv(location(n), 1, glm::value_ptr(v)); }

void Shader::setMat2 (const std::string& n, const glm::mat2& m) const { glUniformMatrix2fv(location(n), 1, GL_FALSE, glm::value_ptr(m)); }
void Shader::setMat3 (const std::string& n, const glm::mat3& m) const { glUniformMatrix3fv(location(n), 1, GL_FALSE, glm::value_ptr(m)); }
void Shader::setMat4 (const std::string& n, const glm::mat4& m) const { glUniformMatrix4fv(location(n), 1, GL_FALSE, glm::value_ptr(m)); }

void Shader::setIntArray(const std::string& n, const int* values, int count) const {
    glUniform1iv(location(n), count, values);
}

// 开发期间每帧（或定时）调用一次：没有文件变化时开销很小（几次 stat()
// 调用），一旦保存了修改过的 .glsl 文件就自动重新编译+链接，调试着色器
// 无需重启整个应用就能立即看到效果。
bool Shader::tryHotReload() {
    // 计算 program 只有一个源文件，单独处理。
    if (!compPath_.empty()) {
        long long c = fileMtime(compPath_);
        if (c == lastSeenMtime_) return false;
        lastSeenMtime_ = c;
        return recompileFromDisk();
    }

    // 比较各文件的 mtime；任一源码变化就重新编译。
    long long v = vertPath_.empty() ? 0 : fileMtime(vertPath_);
    long long f = fragPath_.empty() ? 0 : fileMtime(fragPath_);
    long long g = geomPath_.empty() ? 0 : fileMtime(geomPath_);
    long long tc= tescPath_.empty() ? 0 : fileMtime(tescPath_);
    long long te= tesePath_.empty() ? 0 : fileMtime(tesePath_);
    long long latest = std::max({v, f, g, tc, te});
    if (latest == lastSeenMtime_) return false;
    lastSeenMtime_ = latest;
    return recompileFromDisk();
}

bool Shader::recompileFromDisk() {
    if (!compPath_.empty()) {
        if (compileComputeAndLink(readFile(compPath_))) {
            std::printf("[Shader] Hot-reloaded: %s\n", name_.c_str());
            return true;
        }
        std::fprintf(stderr, "[Shader] Hot-reload failed, keeping old program.\n");
        return false;
    }

    std::string vsrc = vertPath_.empty() ? "" : readFile(vertPath_);
    std::string fsrc = fragPath_.empty() ? "" : readFile(fragPath_);
    std::string gsrc = geomPath_.empty() ? "" : readFile(geomPath_);
    std::string tcsrc= tescPath_.empty() ? "" : readFile(tescPath_);
    std::string tesrc= tesePath_.empty() ? "" : readFile(tesePath_);
    if (compileAndLink(vsrc, fsrc, gsrc, tcsrc, tesrc)) {
        std::printf("[Shader] Hot-reloaded: %s\n", name_.c_str());
        return true;
    }
    std::fprintf(stderr, "[Shader] Hot-reload failed, keeping old program.\n");
    return false;
}

// Shader 类的轻量替代品：编译一对内联的顶点+片元源码（例如直接以原始
// 字符串写在课程 main.cpp 里），返回原始的 GL program 句柄。供不需要
// 热重载和 uniform 缓存、希望着色器源码与使用它的代码写在一起的课程使用。
GLuint buildShaderProgram(const std::string& vsSrc, const std::string& fsSrc,
                          const std::string& name) {
    auto compileStage = [name](GLenum type, const std::string& src) -> GLuint {
        GLuint shader = glCreateShader(type);
        const char* cstr = src.c_str();
        glShaderSource(shader, 1, &cstr, nullptr);
        glCompileShader(shader);

        GLint ok = GL_FALSE;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            GLint logLen = 0;
            glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &logLen);
            std::string log(logLen > 1 ? logLen : 1, '\0');
            glGetShaderInfoLog(shader, logLen, nullptr, log.data());
            std::fprintf(stderr,
                         "[Shader] COMPILE ERROR in %s (%s):\n%s\n",
                         name.c_str(),
                         type == GL_VERTEX_SHADER ? "vertex" : "fragment",
                         log.c_str());
            glDeleteShader(shader);
            return 0;
        }
        return shader;
    };

    GLuint vs = compileStage(GL_VERTEX_SHADER, vsSrc);
    GLuint fs = compileStage(GL_FRAGMENT_SHADER, fsSrc);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return 0;
    }

    GLuint program = glCreateProgram();
    glAttachShader(program, vs);
    glAttachShader(program, fs);
    glLinkProgram(program);

    GLint linked = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (!linked) {
        GLint logLen = 0;
        glGetProgramiv(program, GL_INFO_LOG_LENGTH, &logLen);
        std::string log(logLen > 1 ? logLen : 1, '\0');
        glGetProgramInfoLog(program, logLen, nullptr, log.data());
        std::fprintf(stderr,
                     "[Shader] LINK ERROR in %s:\n%s\n",
                     name.c_str(), log.c_str());
        glDeleteProgram(program);
        program = 0;
    }

    glDeleteShader(vs);
    glDeleteShader(fs);
    return program;
}

}  // namespace gfx
