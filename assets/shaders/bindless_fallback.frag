#version 460 core
// bindless_fallback.frag —— L37：传统「绑定式」纹理路径，作对照与兜底。
//
// 两个作用：
//   1. 对照组：与 bindless.frag 画出完全相同的画面，唯一区别是纹理怎么来。
//      这里只有一个 sampler2D，所以每换一张纹理就必须由 CPU 重新绑定，
//      也就必须切一次 draw call——材质数决定了 draw call 数。
//   2. 兜底：GL_ARB_bindless_texture 是扩展而非核心特性（Intel/AMD 的
//      桌面驱动普遍不暴露），驱动不支持时整个 bindless.frag 都编译不过，
//      此时改用本文件仍能跑完这一课。
//
// 这个对照关系是本课要建立的直觉：无绑定纹理省掉的不是采样开销，
// 而是**为了换纹理而被迫拆分批次**的开销。

in vec3 vWorldPos;
in vec3 vNormal;
in vec2 vUV;
flat in uint vTexIndex;   // 顶点着色器接口必须与 bindless.frag 完全一致

out vec4 FragColor;

uniform sampler2D uTexture;
uniform vec3 uCamPos;
uniform vec3 uLightDir;

void main() {
    vec3 albedo = texture(uTexture, vUV).rgb;

    vec3 N = normalize(vNormal);
    vec3 L = normalize(-uLightDir);
    float diff = 0.5 + 0.5 * dot(N, L);

    vec3 V = normalize(uCamPos - vWorldPos);
    vec3 H = normalize(L + V);
    float spec = pow(max(dot(N, H), 0.0), 48.0) * 0.25;

    vec3 color = albedo * (0.25 + 0.75 * diff) + vec3(spec);
    color = pow(color, vec3(1.0 / 2.2));
    FragColor = vec4(color, 1.0);
}
