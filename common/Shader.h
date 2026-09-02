#pragma once

#include <glad/gl.h>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <memory>
#include <string>
#include <unordered_map>

namespace gfx {

/**
 * @class Shader
 * @brief 编译 + 链接 GLSL 着色器程序，按名字设置 uniform，支持文件修改后热重载。
 *
 * 构造函数接收顶点/片元着色器文件路径（可选几何/细分着色器），
 * 读入源码后编译并链接为一个 program 对象。uniform 的位置在首次按名
 * 查询后会被缓存，之后的设置就是一次直接的 glUniform* 调用。
 *
 * 热重载：`tryHotReload()` 重新检查着色器文件的修改时间（mtime），
 * 若发生变化则重新编译链接。成功后旧的 program 会被*全新的* program
 * 替换——之前设置过的 uniform 值（如 sampler 的纹理单元号）需要重新
 * 设置；若新代码编译失败，则保留旧 program 继续渲染，不会崩溃。
 * 在课程的按键回调里把它绑到 R 键上即可。
 *
 * @code
 *   Shader shader{"path/to.vert", "path/to.frag"};
 *   shader.use();
 *   shader.setMat4("uProjection", proj);
 *   shader.setVec3("uColor", {1, 0, 0});
 * @endcode
 */
class Shader {
public:
    Shader() = default;

    /// 从文件路径构造并编译链接。
    Shader(const std::string& vertexPath,
           const std::string& fragmentPath,
           const std::string& geometryPath  = "",
           const std::string& tessCtrlPath = "",
           const std::string& tessEvalPath = "");

    /// 直接以 GLSL 源码字符串构造。
    Shader(const std::string& name,
           const char* vertexSource,
           const char* fragmentSource,
           const char* geometrySource = nullptr);

    /// 以计算着色器源文件构造（Stage 7 起使用）。
    ///
    /// 计算着色器不能与顶点/片元阶段链接进同一个 program，它自成一个
    /// program。因此这里用静态工厂与上面的图形管线构造函数区分开，
    /// 避免「传一个空的 fragmentPath」这种含糊的重载。
    /// 返回的对象同样支持 tryHotReload()。
    static Shader computeFromFile(const std::string& computePath);

    ~Shader();

    Shader(const Shader&)            = delete;
    Shader& operator=(const Shader&) = delete;
    Shader(Shader&&) noexcept;
    Shader& operator=(Shader&&) noexcept;

    /// 绑定本程序，供下一次绘制调用使用。
    void use() const { glUseProgram(id_); }

    [[nodiscard]] GLuint   id()   const { return id_; }
    [[nodiscard]] bool     valid() const { return id_ != 0; }
    [[nodiscard]] const std::string& name() const { return name_; }

    /// 本程序是否为计算着色器程序。
    [[nodiscard]] bool isCompute() const { return !compPath_.empty(); }

    /// 派发计算着色器的工作组（调用前需先 use()）。
    ///
    /// 三个参数是**工作组个数**，不是线程数：实际线程总数 =
    /// 工作组数 × 着色器里 `layout(local_size_x/y/z)` 声明的组内线程数。
    /// 这是计算着色器最容易搞混的一点——把线程数当工作组数传进来，
    /// 会多派发 local_size 倍的线程，越界写入或性能骤降。
    void dispatch(GLuint groupsX, GLuint groupsY = 1, GLuint groupsZ = 1) const;

    // --- Uniform 设置（按名查询，结果缓存） -------------------------------

    void setBool (const std::string& name, bool value) const;
    void setInt  (const std::string& name, int value) const;
    void setUint (const std::string& name, unsigned int value) const;
    void setFloat(const std::string& name, float value) const;

    void setVec2 (const std::string& name, const glm::vec2& v) const;
    void setVec3 (const std::string& name, const glm::vec3& v) const;
    void setVec4 (const std::string& name, const glm::vec4& v) const;

    void setMat2 (const std::string& name, const glm::mat2& m) const;
    void setMat3 (const std::string& name, const glm::mat3& m) const;
    void setMat4 (const std::string& name, const glm::mat4& m) const;

    /// 以数组形式一次设置多个值（例如 sampler 数组）。
    void setIntArray(const std::string& name, const int* values, int count) const;

    // --- 热重载 ----------------------------------------------------------

    /// 重新检查着色器文件的修改时间，若有变化则重新编译。
    /// @return 程序成功重建时返回 true。
    bool tryHotReload();

    /// 强制从磁盘重新编译（tryHotReload 检测到 mtime 变化时调用）。
    bool recompileFromDisk();

private:
    GLuint      id_   = 0;
    std::string name_;

    // 热重载用的文件路径；以源码字符串构造时为空。
    std::string vertPath_, fragPath_, geomPath_, tescPath_, tesePath_;

    // 计算着色器路径；非空表示这是一个计算 program。
    std::string compPath_;

    // 所有着色器文件中见过的最大 mtime；热重载据此判断文件是否被修改。
    long long lastSeenMtime_ = 0;

    mutable std::unordered_map<std::string, GLint> uniform_cache_;

    GLint location(const std::string& name) const;

    bool compileAndLink(const std::string& vsrc, const std::string& fsrc,
                        const std::string& gsrc, const std::string& tcsrc,
                        const std::string& tesrc);

    /// 计算着色器的编译+链接（单阶段自成 program）。
    bool compileComputeAndLink(const std::string& csrc);
};

using ShaderPtr = std::shared_ptr<Shader>;

/**
 * @brief 编译一对顶点 + 片元着色器并链接为 program。
 *
 * 这是每节课构建内联 GLSL 程序时应使用的辅助函数。相比裸调
 * `glCompileShader`，它会：
 *   - 检查 GL_COMPILE_STATUS，失败时打印完整的编译日志；
 *   - 检查 GL_LINK_STATUS，失败时打印链接日志；
 *   - 任一失败返回 0，让调用方能察觉错误。
 *
 * 如果不做这些检查，编译失败的着色器只会表现为静默的黑屏（甚至崩溃），
 * 非常难排查。
 *
 * @param vsSrc  顶点着色器源码
 * @param fsSrc  片元着色器源码
 * @param name   错误信息中显示的名字（便于定位）
 * @return program 句柄；失败返回 0
 */
GLuint buildShaderProgram(const std::string& vsSrc,
                          const std::string& fsSrc,
                          const std::string& name = "shader");

}  // namespace gfx
