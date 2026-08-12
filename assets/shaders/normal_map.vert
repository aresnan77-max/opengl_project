#version 460 core
// normal_map.vert —— 建立 TBN 基，把切线空间与世界空间连接起来（L24/L25/L28 使用）。
//
// 切线空间（tangent space）是什么：
//   一张法线贴图里存的法线，不是世界空间的方向，而是**相对于表面自身**的
//   方向：+Z 永远是「垂直于表面向外」，+X 沿 UV 的 u 方向，+Y 沿 v 方向。
//   正因为它是相对的，同一张砖墙贴图才能贴在地板、天花板、球面上都成立 ——
//   这就是法线贴图能复用的根本原因。
//
// TBN 矩阵就是这个「相对坐标系」的基：
//   T (tangent)   → u 方向在世界空间里指向哪
//   B (bitangent) → v 方向在世界空间里指向哪
//   N (normal)    → 表面朝向
//   mat3(T, B, N) 是列主序矩阵，把**切线空间向量变换到世界空间**。
//   它的转置（= 正交矩阵的逆）则把世界空间向量变换回切线空间。
//
// 两种实现路线，本课走第一种：
//   (a) 把贴图法线用 TBN 变换到世界空间，再和世界空间的光照方向计算。
//       直观，且和已有的世界空间光照代码无缝衔接。
//   (b) 把光照方向和视线方向用 transpose(TBN) 变换到切线空间，
//       在切线空间里算光照。更省：变换 2 个向量 vs 变换每像素 1 个法线，
//       而且 (b) 的变换可以放在顶点着色器里做（每顶点而非每像素）。
//       实际引擎多用 (b)，视差贴图（L25）也必须在切线空间里做偏移。
//
// Gram-Schmidt 再正交化：
//   经过插值和非均匀缩放，T 与 N 未必还严格垂直。
//   T' = normalize(T - dot(T, N) * N) 把 T 中平行于 N 的成分减掉，
//   恢复正交性。不做这一步在低模上会出现明显的光照歪斜。

layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in vec2 aUV;
layout (location = 3) in vec3 aTangent;
layout (location = 4) in vec3 aBitangent;

out vec3 vFragPos;      // 世界空间
out vec2 vUV;
out vec3 vNormal;       // 世界空间的几何法线（关闭法线贴图时用它）
out mat3 vTBN;          // 切线空间 → 世界空间

uniform mat4  uModel;
uniform mat4  uView;
uniform mat4  uProjection;
uniform float uUVScale;

void main() {
    vFragPos = vec3(uModel * vec4(aPos, 1.0));
    vUV      = aUV * uUVScale;

    // 法线矩阵：非均匀缩放下必须用逆转置，否则法线不再垂直于表面。
    mat3 normalMatrix = mat3(transpose(inverse(uModel)));

    vec3 N = normalize(normalMatrix * aNormal);
    vec3 T = normalize(normalMatrix * aTangent);
    // Gram-Schmidt：把 T 拉回与 N 垂直。
    T = normalize(T - dot(T, N) * N);
    // B 由叉积重算而不是直接用 aBitangent —— 这样一定与 T、N 构成
    // 严格正交的右手基。顺带节省一个顶点属性（很多引擎干脆不存 bitangent，
    // 只存一个符号位来记录手性）。
    vec3 B = cross(N, T);

    vNormal = N;
    vTBN    = mat3(T, B, N);

    gl_Position = uProjection * uView * vec4(vFragPos, 1.0);
}
