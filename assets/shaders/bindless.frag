#version 460 core
// bindless.frag —— L37：无绑定纹理（Bindless Texture）路径。
//
// 传统纹理访问链条：
//   sampler2D uniform → 纹理单元号 → glActiveTexture + glBindTexture
// 纹理单元是一个**全局的、数量有限的**（典型 32 个）状态槽。想画 100 种
// 材质就必须在绘制过程中不断重绑，于是「一次调用画完所有物体」变成不可能。
//
// 无绑定纹理把这条链条整个拆掉：纹理由一个 64 位句柄（handle）直接标识，
// 句柄可以像普通数据一样存进 SSBO/UBO。着色器拿到句柄就地构造 sampler，
// 不经过任何纹理单元。于是：
//   * 一次 draw call 可以采样任意多张不同的纹理
//   * CPU 完全不需要在绘制循环里做绑定
//
// 句柄在 GLSL 里的两种取法（本课用前者，避免额外扩展依赖）：
//   1. uvec2 —— 用 sampler2D(uvec2) 构造，只需 GL_ARB_bindless_texture
//   2. uint64_t —— 更直观，但要再开 GL_ARB_gpu_shader_int64
//
// #extension ... : require 的含义是「驱动不支持就编译失败」。这就是为什么
// main.cpp 必须**在编译着色器之前**检测扩展，不支持时改用 fallback 版本。
#extension GL_ARB_bindless_texture : require

in vec3 vWorldPos;
in vec3 vNormal;
in vec2 vUV;
flat in uint vTexIndex;

out vec4 FragColor;

// 句柄表。每个元素 8 字节（uvec2），在 std430 下 stride 恰好是 8，
// 与 CPU 侧 GLuint64 数组逐字节对应。
layout (std430, binding = 1) readonly buffer HandleBuffer {
    uvec2 handles[];
};

uniform vec3 uCamPos;
uniform vec3 uLightDir;

void main() {
    // 就地把 64 位句柄「重新解释」成一个采样器。这一步没有任何查表或
    // 状态切换——句柄本身就是纹理描述符在显存里的地址。
    //
    // 注意：ARB_bindless_texture 允许句柄在同一次绘制内**逐图元不同**
    // （不要求 dynamically uniform），这正是它的核心价值。代价是硬件
    // 可能需要按 lane 分组循环采样，材质过度碎片化仍会有性能损失。
    sampler2D tex = sampler2D(handles[vTexIndex]);
    vec3 albedo = texture(tex, vUV).rgb;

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
