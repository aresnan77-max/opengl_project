#version 460 core
// model_phong.frag —— 单方向光 Phong 光照 + 材质贴图（L15 使用）。
//
// 与 gl::Model::draw() 的绑定约定：
//   albedo 贴图固定在纹理单元 0（Model::draw 只负责绑定纹理，
//   sampler 的单元号由 CPU 侧在链接后设置一次）。
//   没有 albedo 贴图的网格（uHasAlbedo == false）回退到 uBaseColor——
//   这就是“贴图优先、标量兜底”的材质策略。

in vec3 vFragPos;
in vec3 vNormal;
in vec2 vUV;

out vec4 FragColor;

uniform sampler2D uAlbedo;      // 单元 0
uniform bool  uHasAlbedo;
uniform vec3  uBaseColor;       // 材质 Kd（无贴图时的回退色）

uniform vec3  uLightDir;        // 平行光方向（光线传播方向）
uniform vec3  uLightColor;
uniform vec3  uViewPos;
uniform float uShininess;

void main() {
    // 基础色：有贴图采样贴图，没贴图用材质颜色。
    vec3 albedo = uHasAlbedo ? texture(uAlbedo, vUV).rgb : uBaseColor;

    vec3 N = normalize(vNormal);
    vec3 L = normalize(-uLightDir);              // 指向光源
    vec3 V = normalize(uViewPos - vFragPos);

    // 环境光 + 漫反射 + 镜面高光（Phong）
    vec3 ambient  = 0.1 * albedo;
    float diff    = max(dot(N, L), 0.0);
    vec3 diffuse  = albedo * diff * uLightColor;

    vec3 R        = reflect(-L, N);
    float spec    = pow(max(dot(V, R), 0.0), uShininess);
    vec3 specular = 0.5 * spec * uLightColor;

    FragColor = vec4(ambient + diffuse + specular, 1.0);
}
