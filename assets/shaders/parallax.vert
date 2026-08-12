#version 460 core
// parallax.vert —— 把光照/视线向量变换到**切线空间**（L25 使用）。
//
// 与 L24 的 normal_map.vert 有一个根本区别：
//   L24 走的是「把贴图法线变到世界空间」的路线；
//   L25 必须走反方向 —— 「把视线变到切线空间」。
//
// 为什么视差贴图**必须**在切线空间做：
//   视差偏移的本质是「沿着视线在高度场表面上前进一段，看它先撞到哪里」。
//   高度场 h(u,v) 定义在 UV 平面上，而 UV 平面就是切线空间的 XY 平面。
//   只有把视线也放进这个坐标系，才能直接得到「UV 应该偏移多少」：
//       offset.xy = V.xy / V.z * height
//   V.z 是视线与表面法线的夹角余弦：正视时 V.z≈1，偏移小；
//   掠射时 V.z→0，偏移被放大 —— 这正好符合真实的视差规律
//   （越斜着看，遮挡错位越明显）。
//
// 顺带一个性能优势：
//   变换 2~3 个向量是**每顶点**的开销，而 L24 那种把法线变到世界空间
//   是**每像素**的开销。切线空间光照因此更省，工业界更常用。
//
// transpose(TBN) 为什么等于逆：
//   T、B、N 互相正交且都是单位长度 → TBN 是正交矩阵 → 逆 = 转置。
//   前提是做过 Gram-Schmidt 再正交化，否则转置只是近似逆。

layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in vec2 aUV;
layout (location = 3) in vec3 aTangent;
layout (location = 4) in vec3 aBitangent;

out VS_OUT {
    vec3 fragPos;           // 世界空间（只用于计算距离衰减）
    vec2 uv;
    vec3 tangentLightPos;   // 以下三个都在切线空间
    vec3 tangentViewPos;
    vec3 tangentFragPos;
} vs_out;

uniform mat4  uModel;
uniform mat4  uView;
uniform mat4  uProjection;
uniform float uUVScale;
uniform vec3  uLightPos;
uniform vec3  uViewPos;

void main() {
    vec3 worldPos = vec3(uModel * vec4(aPos, 1.0));
    vs_out.fragPos = worldPos;
    vs_out.uv      = aUV * uUVScale;

    mat3 normalMatrix = mat3(transpose(inverse(uModel)));
    vec3 N = normalize(normalMatrix * aNormal);
    vec3 T = normalize(normalMatrix * aTangent);
    T = normalize(T - dot(T, N) * N);
    vec3 B = cross(N, T);

    // 注意是 transpose：世界空间 → 切线空间。
    mat3 worldToTangent = transpose(mat3(T, B, N));

    vs_out.tangentLightPos = worldToTangent * uLightPos;
    vs_out.tangentViewPos  = worldToTangent * uViewPos;
    vs_out.tangentFragPos  = worldToTangent * worldPos;

    gl_Position = uProjection * uView * vec4(worldPos, 1.0);
}
