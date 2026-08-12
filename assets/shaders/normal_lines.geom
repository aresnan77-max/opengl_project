#version 460 core
// normal_lines.geom —— 法线可视化：为每个三角形长出「刺」（L22 使用）。
//
// 这是几何着色器最实用的场景：**输入图元的类型和输出图元的类型不同**。
// 进来的是三角形，出去的是线段 —— 顶点/片元着色器都做不到这件事。
//
//   layout (triangles) in;                     → 3 个顶点一组
//   layout (line_strip, max_vertices = 8) out; → 4 条线段 × 2 顶点 = 8
//
// 画两种法线，颜色区分，用途完全不同：
//   * 顶点法线（青色，从每个顶点长出）—— 光照实际使用的就是它。
//     球体上应当均匀发散；如果某处方向突变或长度异常，
//     说明模型的法线数据有问题（导出设置错误、或缺少平滑组）。
//   * 面法线（黄色，从三角形重心长出）—— 由顶点位置叉积算出。
//     它揭示的是**绕行方向**：如果面法线朝着模型内部，
//     说明该三角形绕行方向反了，开启背面剔除时（L19）它会消失。
//
// 典型排查场景：模型光照发黑 → 打开法线可视化 → 发现刺朝内 →
// 要么法线导出反了，要么绕行方向反了。这比盯着黑屏猜要快得多。
//
// 注意：本着色器只画线，不做光照，所以它是**额外一个 pass**：
// 先正常画模型，再用它叠一层线。两个 pass 用的是同一份网格数据。

layout (triangles) in;
layout (line_strip, max_vertices = 8) out;

in VS_OUT {
    vec3 worldPos;
    vec3 normal;
    vec2 uv;
} gs_in[];

out vec3 vLineColor;

uniform mat4  uView;
uniform mat4  uProjection;
uniform float uLength;          // 刺的长度（世界空间单位）
uniform bool  uShowVertexNormals;
uniform bool  uShowFaceNormals;

// 世界坐标 → 裁剪空间，并顺手发射一个顶点。
void emitAt(vec3 worldPos, vec3 color) {
    vLineColor  = color;
    gl_Position = uProjection * uView * vec4(worldPos, 1.0);
    EmitVertex();
}

void main() {
    if (uShowVertexNormals) {
        const vec3 kVertexColor = vec3(0.15, 0.95, 0.95);   // 青
        for (int i = 0; i < 3; ++i) {
            vec3 p = gs_in[i].worldPos;
            emitAt(p, kVertexColor);
            emitAt(p + normalize(gs_in[i].normal) * uLength, kVertexColor);
            // 每条线段都要 EndPrimitive，否则 line_strip 会把它们
            // **首尾相连**成一条折线 —— 屏幕上会出现莫名其妙的连线。
            EndPrimitive();
        }
    }

    if (uShowFaceNormals) {
        const vec3 kFaceColor = vec3(1.0, 0.85, 0.2);        // 黄
        // 重心 = 三个顶点的平均值，是「代表整个三角形」最自然的位置。
        vec3 center = (gs_in[0].worldPos + gs_in[1].worldPos + gs_in[2].worldPos) / 3.0;
        vec3 n = normalize(cross(gs_in[1].worldPos - gs_in[0].worldPos,
                                gs_in[2].worldPos - gs_in[0].worldPos));
        emitAt(center, kFaceColor);
        emitAt(center + n * uLength * 1.3, kFaceColor);
        EndPrimitive();
    }
}
