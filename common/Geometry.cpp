#include "Geometry.h"

#include <array>
#include <cmath>
#include <map>
#include <utility>
#include <vector>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace gfx::geometry {

MeshData quad(float size) {
    const float h = size * 0.5f;
    MeshData m;
    // 切线/副切线不能留空：法线贴图（L24）与视差贴图（L25）需要用
    // TBN 基把切线空间的向量变换到世界空间，全零的切线会让整个 TBN
    // 退化成奇异矩阵，表现为表面全黑。
    // 这个四边形在 XY 平面上朝 +Z，UV 的 u 沿 +X、v 沿 +Y，
    // 因此 T=(1,0,0)、B=(0,1,0)，且 T×B = (0,0,1) = N —— 右手系，
    // 与 OpenGL 风格的切线空间法线贴图约定一致。
    m.vertices = {
        // pos                         normal      uv            tangent    bitangent
        {{-h, -h, 0.0f}, {0, 0, 1}, {0.0f, 0.0f}, {1, 0, 0}, {0, 1, 0}},
        {{ h, -h, 0.0f}, {0, 0, 1}, {1.0f, 0.0f}, {1, 0, 0}, {0, 1, 0}},
        {{ h,  h, 0.0f}, {0, 0, 1}, {1.0f, 1.0f}, {1, 0, 0}, {0, 1, 0}},
        {{-h,  h, 0.0f}, {0, 0, 1}, {0.0f, 1.0f}, {1, 0, 0}, {0, 1, 0}},
    };
    m.indices = {0, 1, 2, 2, 3, 0};
    return m;
}

MeshData fullscreenTriangle() {
    MeshData m;
    // 用一个三角形盖住整个屏幕；UV 跨度 [0,1]。
    m.vertices = {
        {{-1.0f, -1.0f, 0.0f}, {0, 0, 1}, {0.0f, 0.0f}, {1, 0, 0}, {0, 1, 0}},
        {{ 3.0f, -1.0f, 0.0f}, {0, 0, 1}, {2.0f, 0.0f}, {1, 0, 0}, {0, 1, 0}},
        {{-1.0f,  3.0f, 0.0f}, {0, 0, 1}, {0.0f, 2.0f}, {1, 0, 0}, {0, 1, 0}},
    };
    m.indices = {0, 1, 2};
    return m;
}

MeshData cube(float size) {
    const float h = size * 0.5f;
    MeshData m;

    struct FaceDef {
        glm::vec3 n;
        glm::vec3 corners[4];
        glm::vec2 uvs[4];
    };

    const FaceDef faces[6] = {
        // +X
        {{ 1, 0, 0},
         {{ h, -h, -h}, { h, -h,  h}, { h,  h,  h}, { h,  h, -h}},
         {{0, 0}, {1, 0}, {1, 1}, {0, 1}}},
        // -X
        {{-1, 0, 0},
         {{-h, -h,  h}, {-h, -h, -h}, {-h,  h, -h}, {-h,  h,  h}},
         {{0, 0}, {1, 0}, {1, 1}, {0, 1}}},
        // +Y
        {{ 0, 1, 0},
         {{-h,  h,  h}, {-h,  h, -h}, { h,  h, -h}, { h,  h,  h}},
         {{0, 0}, {1, 0}, {1, 1}, {0, 1}}},
        // -Y
        {{ 0,-1, 0},
         {{-h, -h, -h}, {-h, -h,  h}, { h, -h,  h}, { h, -h, -h}},
         {{0, 0}, {1, 0}, {1, 1}, {0, 1}}},
        // +Z
        {{ 0, 0, 1},
         {{-h, -h,  h}, { h, -h,  h}, { h,  h,  h}, {-h,  h,  h}},
         {{0, 0}, {1, 0}, {1, 1}, {0, 1}}},
        // -Z
        {{ 0, 0,-1},
         {{ h, -h, -h}, {-h, -h, -h}, {-h,  h, -h}, { h,  h, -h}},
         {{0, 0}, {1, 0}, {1, 1}, {0, 1}}},
    };

    for (const auto& f : faces) {
        glm::vec3 tangent  {};
        glm::vec3 bitangent{};
        // 切线沿 U 方向（corners[1] - corners[0]）。
        tangent = glm::normalize(f.corners[1] - f.corners[0]);
        bitangent = glm::normalize(glm::cross(f.n, tangent));

        GLuint base = static_cast<GLuint>(m.vertices.size());
        for (int i = 0; i < 4; ++i) {
            m.vertices.push_back({
                f.corners[i],
                f.n,
                f.uvs[i],
                tangent,
                bitangent,
            });
        }
        m.indices.insert(m.indices.end(), {base, base + 1, base + 2,
                                           base, base + 2, base + 3});
    }
    return m;
}

MeshData sphere(float radius, int slices, int stacks) {
    MeshData m;
    for (int y = 0; y <= stacks; ++y) {
        for (int x = 0; x <= slices; ++x) {
            float u = static_cast<float>(x) / slices;
            float v = static_cast<float>(y) / stacks;
            float theta = u * 2.0f * static_cast<float>(M_PI);
            float phi   = v * static_cast<float>(M_PI);

            glm::vec3 pos(
                radius * std::sin(phi) * std::cos(theta),
                radius * std::cos(phi),
                radius * std::sin(phi) * std::sin(theta)
            );
            glm::vec3 normal = glm::normalize(pos);
            glm::vec2 uv(u, 1.0f - v);
            glm::vec3 tangent = glm::normalize(glm::cross({0, 1, 0}, normal));
            glm::vec3 bitangent = glm::normalize(glm::cross(normal, tangent));

            m.vertices.push_back({pos, normal, uv, tangent, bitangent});
        }
    }
    for (int y = 0; y < stacks; ++y) {
        for (int x = 0; x < slices; ++x) {
            GLuint a = static_cast<GLuint>(y * (slices + 1) + x);
            GLuint b = a + 1;
            GLuint c = a + static_cast<GLuint>(slices + 1);
            GLuint d = c + 1;
            m.indices.insert(m.indices.end(), {a, c, b, b, c, d});
        }
    }
    return m;
}

MeshData plane(float width, float depth, int xSegments, int ySegments) {
    MeshData m;
    const float hw = width  * 0.5f;
    const float hd = depth  * 0.5f;
    const float dx = width  / xSegments;
    const float dz = depth  / ySegments;

    for (int y = 0; y <= ySegments; ++y) {
        for (int x = 0; x <= xSegments; ++x) {
            glm::vec3 pos(-hw + x * dx, 0.0f, -hd + y * dz);
            glm::vec2 uv(static_cast<float>(x) / xSegments,
                         static_cast<float>(y) / ySegments);
            m.vertices.push_back({pos, {0, 1, 0}, uv, {1, 0, 0}, {0, 0, 1}});
        }
    }
    for (int y = 0; y < ySegments; ++y) {
        for (int x = 0; x < xSegments; ++x) {
            GLuint a = static_cast<GLuint>(y * (xSegments + 1) + x);
            GLuint b = a + 1;
            GLuint c = a + static_cast<GLuint>(xSegments + 1);
            GLuint d = c + 1;
            m.indices.insert(m.indices.end(), {a, c, b, b, c, d});
        }
    }
    return m;
}

MeshData cylinder(float radius, float height, int segments) {
    MeshData m;
    const float hh = height * 0.5f;
    for (int i = 0; i <= segments; ++i) {
        float u = static_cast<float>(i) / segments;
        float theta = u * 2.0f * static_cast<float>(M_PI);
        float x = std::cos(theta);
        float z = std::sin(theta);
        // 每个环步进生成两个顶点（上 + 下）。
        m.vertices.push_back({
            {x * radius,  hh, z * radius}, {x, 0.0f, z}, {u, 0.0f},
            {-z, 0.0f, x}, {0, 1, 0}
        });
        m.vertices.push_back({
            {x * radius, -hh, z * radius}, {x, 0.0f, z}, {u, 1.0f},
            {-z, 0.0f, x}, {0, 1, 0}
        });
    }
    for (int i = 0; i < segments; ++i) {
        GLuint a = static_cast<GLuint>(i * 2);
        GLuint b = a + 1;
        GLuint c = a + 2;
        GLuint d = a + 3;
        m.indices.insert(m.indices.end(), {a, c, b, b, c, d});
    }
    return m;
}

MeshData torus(float outerRadius, float innerRadius, int segments, int sides) {
    MeshData m;
    for (int i = 0; i <= segments; ++i) {
        float u = static_cast<float>(i) / segments;
        float theta = u * 2.0f * static_cast<float>(M_PI);
        for (int j = 0; j <= sides; ++j) {
            float v = static_cast<float>(j) / sides;
            float phi = v * 2.0f * static_cast<float>(M_PI);
            float cx = std::cos(theta);
            float sx = std::sin(theta);
            float r = innerRadius * std::cos(phi);
            glm::vec3 pos(
                (outerRadius + r) * cx,
                innerRadius * std::sin(phi),
                (outerRadius + r) * sx
            );
            glm::vec3 normal = glm::normalize(glm::vec3(cx * std::cos(phi),
                                                        std::sin(phi),
                                                        sx * std::cos(phi)));
            glm::vec3 tangent = glm::normalize(glm::vec3(-sx, 0, cx));
            glm::vec3 bitangent = glm::normalize(glm::cross(normal, tangent));
            m.vertices.push_back({pos, normal, {u, v}, tangent, bitangent});
        }
    }
    for (int i = 0; i < segments; ++i) {
        for (int j = 0; j < sides; ++j) {
            GLuint a = static_cast<GLuint>((i) * (sides + 1) + j);
            GLuint b = a + static_cast<GLuint>(sides + 1);
            GLuint c = a + 1;
            GLuint d = b + 1;
            m.indices.insert(m.indices.end(), {a, b, c, c, b, d});
        }
    }
    return m;
}

// 二十面体细分球（icosphere）从正二十面体（20 个等边三角形、12 个顶点）
// 出发，反复把每个三角形一分为四，并把新顶点推回球面。与 sphere() 的
// 经纬网格不同——经纬球在极点附近顶点挤成一团、赤道附近又被拉长——
// icosphere 的三角形在各处大小接近一致，因此是 PBR 着色和位移/细分
// 演示的首选基础网格。
namespace {

// 切分三角形 (a, b, c) 需要在每条边的中点处新建一个顶点。共享同一条边
// 的两个三角形必须复用*同一个*中点顶点（而不是各建一个），否则球面上
// 会出现可见的接缝/裂缝。这个缓存以边（两个顶点索引）为键、中点顶点
// 索引为值，保证无论多少三角形共享这条边，中点只计算并压入
// `positions` 一次。
GLuint getOrCreateMidpoint(std::vector<glm::vec3>& positions,
                           std::map<std::pair<GLuint, GLuint>, GLuint>& cache,
                           float radius, GLuint i0, GLuint i1) {
    // 先统一 (i0, i1) 的顺序，使 (i0, i1) 和 (i1, i0) 命中同一缓存项。
    auto key = i0 < i1 ? std::make_pair(i0, i1) : std::make_pair(i1, i0);
    if (auto it = cache.find(key); it != cache.end()) {
        return it->second;
    }
    // 取两端点的平均，再归一化并乘以半径，把新点推回球面（朴素的
    // 中点会落在球面*内侧*，因为球面上两点的连线会低于球面）。
    glm::vec3 mid = glm::normalize(positions[i0] + positions[i1]) * radius;
    GLuint index = static_cast<GLuint>(positions.size());
    positions.push_back(mid);
    cache[key] = index;
    return index;
}

}  // namespace

MeshData icosphere(float radius, int subdivisions) {
    // 正二十面体的 12 个顶点，用黄金比例 `t` 表示——这是标准构造法：
    // 三个两两垂直的黄金矩形，其 12 个角点到原点等距，归一化后即为
    // 正二十面体。
    const float t = (1.0f + std::sqrt(5.0f)) / 2.0f;

    std::vector<glm::vec3> positions = {
        glm::normalize(glm::vec3(-1,  t,  0)) * radius,
        glm::normalize(glm::vec3( 1,  t,  0)) * radius,
        glm::normalize(glm::vec3(-1, -t,  0)) * radius,
        glm::normalize(glm::vec3( 1, -t,  0)) * radius,
        glm::normalize(glm::vec3( 0, -1,  t)) * radius,
        glm::normalize(glm::vec3( 0,  1,  t)) * radius,
        glm::normalize(glm::vec3( 0, -1, -t)) * radius,
        glm::normalize(glm::vec3( 0,  1, -t)) * radius,
        glm::normalize(glm::vec3( t,  0, -1)) * radius,
        glm::normalize(glm::vec3( t,  0,  1)) * radius,
        glm::normalize(glm::vec3(-t,  0, -1)) * radius,
        glm::normalize(glm::vec3(-t,  0,  1)) * radius,
    };

    // 连接这 12 个顶点的 20 个三角形面，以索引三元组列出——这张固定
    // 的表只是“哪些角点组成二十面体的每个面”，与半径无关，所有
    // icosphere 通用。
    std::vector<std::array<GLuint, 3>> faces = {
        {0, 11, 5}, {0, 5, 1},  {0, 1, 7},   {0, 7, 10}, {0, 10, 11},
        {1, 5, 9},  {5, 11, 4}, {11, 10, 2}, {10, 7, 6}, {7, 1, 8},
        {3, 9, 4},  {3, 4, 2},  {3, 2, 6},   {3, 6, 8},  {3, 8, 9},
        {4, 9, 5},  {2, 4, 11}, {6, 2, 10},  {8, 6, 7},  {9, 8, 1},
    };

    // 每一轮细分把每个三角形沿三条边的中点（ab, bc, ca）切成 4 个
    // 小三角形：
    //
    //          a                    a
    //         .  .                .  .
    //        .    .      ->      ab---ca
    //       .      .            .  .  .  .
    //      b........c          b....bc....c
    //
    // 进行 `subdivisions` 轮后，三角形数量从 20 增长到 20 * 4^subdivisions，
    // 每个三角形的尺寸相应缩小——细分越多球面越平滑，代价是要绘制的
    // 顶点/三角形更多。
    for (int level = 0; level < subdivisions; ++level) {
        std::map<std::pair<GLuint, GLuint>, GLuint> midpointCache;
        std::vector<std::array<GLuint, 3>> next;
        next.reserve(faces.size() * 4);

        for (const auto& f : faces) {
            GLuint ab = getOrCreateMidpoint(positions, midpointCache, radius, f[0], f[1]);
            GLuint bc = getOrCreateMidpoint(positions, midpointCache, radius, f[1], f[2]);
            GLuint ca = getOrCreateMidpoint(positions, midpointCache, radius, f[2], f[0]);

            next.push_back({f[0], ab, ca});
            next.push_back({f[1], bc, ab});
            next.push_back({f[2], ca, bc});
            next.push_back({ab, bc, ca});
        }
        faces = std::move(next);
    }

    // 把裸的位置列表 + 面列表转换为完整的 Vertex 记录。
    // 由于每个顶点到原点的距离都是 `radius`，外法线就是（归一化的）
    // 位置方向——与上面 sphere() 用的技巧相同。
    MeshData m;
    m.vertices.reserve(positions.size());
    for (const glm::vec3& pos : positions) {
        glm::vec3 normal = glm::normalize(pos);
        // 球面 UV：经度（绕 Y 的 atan2）作 u，纬度（高度的 asin）作 v——
        // 与 sphere() 采用同一约定，两种球体之间贴图/材质行为一致。
        float u = 0.5f + std::atan2(normal.z, normal.x) / (2.0f * static_cast<float>(M_PI));
        float v = 0.5f - std::asin(normal.y) / static_cast<float>(M_PI);
        glm::vec3 tangent = glm::normalize(glm::cross({0, 1, 0}, normal));
        glm::vec3 bitangent = glm::normalize(glm::cross(normal, tangent));
        m.vertices.push_back({pos, normal, {u, v}, tangent, bitangent});
    }
    m.indices.reserve(faces.size() * 3);
    for (const auto& f : faces) {
        m.indices.insert(m.indices.end(), {f[0], f[1], f[2]});
    }
    return m;
}

}  // namespace gfx::geometry
