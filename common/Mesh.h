#pragma once

#include <glad/gl.h>
#include <glm/glm.hpp>

#include <memory>
#include <string>
#include <vector>

namespace gfx {

/// 通用 Mesh 类使用的顶点布局：位置、法线、UV、切线（供法线贴图/视差
/// 贴图使用）和副切线。布局保持固定，让同一套 VAO 设置能跨课程复用。
struct Vertex {
    glm::vec3 position;
    glm::vec3 normal;
    glm::vec2 texCoord;
    glm::vec3 tangent;
    glm::vec3 bitangent;
};

struct MeshData {
    std::vector<Vertex>  vertices;
    std::vector<GLuint>  indices;
};

/**
 * @class Mesh
 * @brief 可绘制的三角形网格，持有 VAO/VBO/EBO，使用索引绘制。
 *
 * 每个网格拥有自己的 GL 缓冲。材质（纹理）保存在拥有这些网格的
 * Model 上——Mesh 只知道如何在着色器已绑定时画出自己。后续可通过
 * 子类/模板扩展到实例化绘制和 multi-draw-indirect。
 */
class Mesh {
public:
    Mesh() = default;
    explicit Mesh(const MeshData& data, const std::string& debugName = "mesh");
    ~Mesh();

    Mesh(const Mesh&)            = delete;
    Mesh& operator=(const Mesh&) = delete;
    Mesh(Mesh&& o) noexcept { *this = std::move(o); }
    Mesh& operator=(Mesh&& o) noexcept {
        if (this != &o) {
            if (vao_) glDeleteVertexArrays(1, &vao_);
            if (vbo_) glDeleteBuffers(1, &vbo_);
            if (ebo_) glDeleteBuffers(1, &ebo_);
            vao_ = o.vao_; vbo_ = o.vbo_; ebo_ = o.ebo_;
            indexCount_ = o.indexCount_;
            vertexCount_= o.vertexCount_;
            o.vao_ = o.vbo_ = o.ebo_ = 0;
        }
        return *this;
    }

    /// 用 glDrawElements 绘制。假定着色器已绑定。
    void draw() const;

    /// 一次绘制 @instanceCount 个实例（实例化渲染）。
    void drawInstanced(int instanceCount) const;

    [[nodiscard]] GLuint vao() const { return vao_; }
    [[nodiscard]] GLuint vbo() const { return vbo_; }
    [[nodiscard]] GLuint ebo() const { return ebo_; }
    [[nodiscard]] GLsizei indexCount()  const { return indexCount_; }
    [[nodiscard]] GLsizei vertexCount() const { return vertexCount_; }

private:
    GLuint  vao_ = 0;
    GLuint  vbo_ = 0;
    GLuint  ebo_ = 0;
    GLsizei indexCount_  = 0;
    GLsizei vertexCount_ = 0;
};

using MeshPtr = std::shared_ptr<Mesh>;

}  // namespace gfx
