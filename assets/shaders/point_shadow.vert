#version 460 core
// point_shadow.vert —— L27 主 pass 的顶点着色器。
//
// 和 L26 的 shadow_map.vert 相比少了一样东西：**没有 lightSpacePos**。
// 原因很直接 —— 点光源的阴影贴图是立方体贴图，
// 采样它不需要 UV，只需要一个**方向向量**：
//   dir = fragPos - lightPos
// 这个方向可以在片元着色器里现算，没必要在顶点阶段传下来。
//
// 换句话说，从「一张 2D 图 + 一个矩阵」变成了「一个立方体 + 一个方向」，
// 这就是点光源阴影相对定向光阴影的全部结构差异。

layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in vec2 aUV;

out VS_OUT {
    vec3 fragPos;
    vec3 normal;
    vec2 uv;
} vs_out;

uniform mat4  uModel;
uniform mat4  uView;
uniform mat4  uProjection;
uniform float uUVScale;
uniform bool  uReverseNormals;   // 房间内壁需要把法线翻过来

void main() {
    vs_out.fragPos = vec3(uModel * vec4(aPos, 1.0));
    vec3 n = uReverseNormals ? -aNormal : aNormal;
    vs_out.normal = normalize(mat3(transpose(inverse(uModel))) * n);
    vs_out.uv     = aUV * uUVScale;

    gl_Position = uProjection * uView * vec4(vs_out.fragPos, 1.0);
}
