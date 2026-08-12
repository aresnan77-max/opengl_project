#version 460 core
// lit.vert —— Stage 4 通用光照顶点着色器（L17 / L20 使用）。
//
// 与 model_phong.vert 的区别：这里不假设模型一定带贴图，
// 贴图的有无由片元着色器的 uHasTexture 决定，因此同一份着色器
// 既能画棋盘格地板，也能画纯色立方体。

layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in vec2 aUV;

out vec3 vFragPos;
out vec3 vNormal;
out vec2 vUV;

uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProjection;

// UV 平铺倍数：地板这类大面积网格需要把纹理重复多次才不会被拉伸。
// 由 CPU 侧每次绘制前显式设置（纯色物体传 1.0）。
uniform float uUVScale;

void main() {
    vFragPos = vec3(uModel * vec4(aPos, 1.0));
    vNormal  = mat3(transpose(inverse(uModel))) * aNormal;
    vUV      = aUV * uUVScale;
    gl_Position = uProjection * uView * vec4(vFragPos, 1.0);
}
