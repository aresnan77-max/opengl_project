#version 460 core
// lit.frag —— Stage 4 通用光照片元着色器（L17 / L20 使用）。
//
// 一个方向光的 Phong 光照，基础色来自「贴图优先、uColor 兜底」：
//   uHasTexture == true  → 采样 uTex（纹理单元 0）
//   uHasTexture == false → 使用 uColor
// 这样一份着色器就能同时服务贴图地板和纯色立方体，
// 让课程的注意力集中在本课真正要讲的状态机（模板/混合/剔除）上。

in vec3 vFragPos;
in vec3 vNormal;
in vec2 vUV;

out vec4 FragColor;

uniform sampler2D uTex;         // 纹理单元 0
uniform bool  uHasTexture;
uniform vec3  uColor;

uniform vec3  uLightDir;        // 平行光的传播方向
uniform vec3  uViewPos;

void main() {
    vec3 base = uHasTexture ? texture(uTex, vUV).rgb : uColor;

    vec3 N = normalize(vNormal);
    vec3 L = normalize(-uLightDir);
    vec3 V = normalize(uViewPos - vFragPos);

    vec3  ambient = 0.25 * base;
    float diff    = max(dot(N, L), 0.0);
    vec3  diffuse = 0.75 * diff * base;

    // Blinn-Phong 的半程向量：比 Phong 的 reflect() 少一次运算，
    // 且大入射角下的高光形状更接近真实。
    vec3  H       = normalize(L + V);
    float spec    = pow(max(dot(N, H), 0.0), 64.0);
    vec3  specular= vec3(0.25) * spec;

    FragColor = vec4(ambient + diffuse + specular, 1.0);
}
