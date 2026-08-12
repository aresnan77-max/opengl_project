#version 460 core
// shadow_map.vert —— 主 pass：除了常规光照数据，还要输出「光空间坐标」。
//
// 阴影判定的完整链条：
//   1. 深度 pass 里，光源用 uLightSpaceMatrix 把场景变到光的裁剪空间，
//      深度图记下了每个光空间 (x,y) 上最近表面的深度。
//   2. 主 pass 里，把当前片元**用同一个矩阵**也变到光空间，
//      得到它自己的 (x, y, z)。
//   3. 用 (x,y) 去查深度图 → 得到「光看到的最近深度」。
//      比较它与自己的 z：如果自己更远，说明前面有东西挡着 → 在阴影里。
//
// 这里输出的是**未做透视除法**的 clip 空间坐标（vec4）。
// 除法留到片元着色器里做，因为插值必须在齐次坐标下进行 ——
// 提前除会让插值结果错误（同样的原因让透视校正插值存在）。
// 定向光用正交投影时 w 恒为 1，除不除都一样；但保持统一写法，
// 换成聚光灯（透视）时代码不用改。

layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in vec2 aUV;

out VS_OUT {
    vec3 fragPos;
    vec3 normal;
    vec2 uv;
    vec4 lightSpacePos;
} vs_out;

uniform mat4  uModel;
uniform mat4  uView;
uniform mat4  uProjection;
uniform mat4  uLightSpaceMatrix;
uniform float uUVScale;

void main() {
    vs_out.fragPos = vec3(uModel * vec4(aPos, 1.0));
    vs_out.normal  = normalize(mat3(transpose(inverse(uModel))) * aNormal);
    vs_out.uv      = aUV * uUVScale;
    vs_out.lightSpacePos = uLightSpaceMatrix * vec4(vs_out.fragPos, 1.0);

    gl_Position = uProjection * uView * vec4(vs_out.fragPos, 1.0);
}
