#include "Mesh.h"
#include "Debug.h"

#include <cstdio>

namespace gfx {

Mesh::Mesh(const MeshData& data, const std::string& debugName) {
    if (data.vertices.empty()) {
        std::fprintf(stderr, "[Mesh] Empty vertex data.\n");
        return;
    }

    vertexCount_ = static_cast<GLsizei>(data.vertices.size());
    indexCount_  = static_cast<GLsizei>(data.indices.size());

    // 这里有三个 GL 对象协同工作：
    //   VAO（顶点数组对象）——记住*如何*读取顶点数据（下面设置的属性
    //     布局），每次绘制前不必重新指定；绑定 VAO 即可。
    //   VBO（顶点缓冲对象）——真正的顶点数据（位置、法线……），
    //     存放在 GPU 显存中。
    //   EBO（索引缓冲对象）——指向 VBO 的索引列表，让共享顶点（如立方体
    //     的公共角点）能被多个三角形复用，而不必重复存储。
    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &vbo_);
    glGenBuffers(1, &ebo_);

    // 先绑定 VAO，下面所有的缓冲绑定 + 属性设置调用都会被记录*进*
    // 这个 VAO 的状态，而不是影响全局状态。
    glBindVertexArray(vao_);

    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER,
                 vertexCount_ * sizeof(Vertex),
                 data.vertices.data(),
                 GL_STATIC_DRAW);

    if (indexCount_ > 0) {
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo_);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER,
                     indexCount_ * sizeof(GLuint),
                     data.indices.data(),
                     GL_STATIC_DRAW);
    }

    // 顶点属性布局——必须与上面的 `Vertex` 结构体一致。
    // 每次 glVertexAttribPointer 调用告诉 GPU，对某个属性槽位：
    // “从每个 Vertex 的这个字节偏移处读 N 个 float，每隔 sizeof(Vertex)
    // 字节重复一次”——offsetof() 直接从结构体定义算出该字节偏移，因此
    // 即使 Vertex 的字段顺序将来调整，这些偏移也能自动保持正确。
    // 位置 position (vec3) → 属性槽 0
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                          reinterpret_cast<void*>(offsetof(Vertex, position)));
    // 法线 normal (vec3) → 属性槽 1
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                          reinterpret_cast<void*>(offsetof(Vertex, normal)));
    // 纹理坐标 texCoord (vec2) → 属性槽 2
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                          reinterpret_cast<void*>(offsetof(Vertex, texCoord)));
    // 切线 tangent (vec3) → 属性槽 3
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                          reinterpret_cast<void*>(offsetof(Vertex, tangent)));
    // 副切线 bitangent (vec3) → 属性槽 4
    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                          reinterpret_cast<void*>(offsetof(Vertex, bitangent)));

    // 解绑 VAO，防止别处的后续代码误修改本网格的顶点布局。
    glBindVertexArray(0);

    gfx::labelObject(GL_VERTEX_ARRAY, debugName, vao_);
    gfx::labelObject(GL_BUFFER, debugName + ".vbo", vbo_);
    if (ebo_) gfx::labelObject(GL_BUFFER, debugName + ".ebo", ebo_);
}

Mesh::~Mesh() {
    if (vao_) glDeleteVertexArrays(1, &vao_);
    if (vbo_) glDeleteBuffers(1, &vbo_);
    if (ebo_) glDeleteBuffers(1, &ebo_);
}

// 绑定 VAO 一次调用就恢复本网格的完整属性布局；glDrawElements 按 EBO 的
// 索引决定 VBO 中哪些顶点组成每个三角形，而 glDrawArrays（无 EBO）只是
// 按顺序每 3 个顶点读一次。
void Mesh::draw() const {
    if (!vao_) return;
    glBindVertexArray(vao_);
    if (indexCount_ > 0) {
        glDrawElements(GL_TRIANGLES, indexCount_, GL_UNSIGNED_INT, nullptr);
    } else {
        glDrawArrays(GL_TRIANGLES, 0, vertexCount_);
    }
    glBindVertexArray(0);
}

// 与 draw() 相同，但单次 GPU 调用就画出 `instanceCount` 份副本——适合
// 绘制大量相同网格（如一片草地），比循环调 draw() 快得多，因为一次
// “draw call”的驱动开销只付一次，而不是每个实例付一次。
void Mesh::drawInstanced(int instanceCount) const {
    if (!vao_ || instanceCount <= 0) return;
    glBindVertexArray(vao_);
    if (indexCount_ > 0) {
        glDrawElementsInstanced(GL_TRIANGLES, indexCount_, GL_UNSIGNED_INT,
                                nullptr, instanceCount);
    } else {
        glDrawArraysInstanced(GL_TRIANGLES, 0, vertexCount_, instanceCount);
    }
    glBindVertexArray(0);
}

}  // namespace gfx
