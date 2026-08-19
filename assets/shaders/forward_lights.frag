#version 460 core
// forward_lights.frag —— L39 的对照组：同样的光照，前向渲染版本。
//
// 这个文件存在的唯一目的是**公平对比**。它的光照公式和
// deferred_lighting.frag 一字不差（衰减、窗函数、Reinhard、gamma 全同），
// 所以两条路径的画面应该几乎完全一样，差异只来自：
//   - 前向：每个物体的每个片元都要遍历全部光源，被遮挡的片元也算了
//   - 延迟：每个屏幕像素只算一次
//
// 顶点着色器复用 gbuffer.vert：前向渲染需要的插值量（世界位置、法线、
// UV）恰好就是几何 pass 要写进 G-Buffer 的那几样，这不是巧合——延迟
// 渲染做的事就是把它们先存下来再用。

in vec3 vWorldPos;
in vec3 vNormal;
in vec2 vUV;

out vec4 FragColor;

struct Light {
    vec4 posRadius;
    vec4 color;
};
layout (std430, binding = 0) readonly buffer LightBuffer {
    Light lights[];
};

uniform sampler2D uAlbedoTex;
uniform vec3  uTint;
uniform float uSpecular;

uniform int   uLightCount;
uniform vec3  uCamPos;
uniform float uAmbient;

void main() {
    vec3  albedo = texture(uAlbedoTex, vUV).rgb * uTint;
    vec3  N      = normalize(vNormal);
    vec3  V      = normalize(uCamPos - vWorldPos);

    vec3 lighting = albedo * uAmbient;

    for (int i = 0; i < uLightCount; ++i) {
        vec3  lightPos = lights[i].posRadius.xyz;
        float radius   = lights[i].posRadius.w;
        vec3  lightCol = lights[i].color.rgb;

        vec3  toLight = lightPos - vWorldPos;
        float dist    = length(toLight);
        if (dist > radius) continue;

        vec3  L    = toLight / max(dist, 1e-4);
        float diff = max(dot(N, L), 0.0);

        vec3  H    = normalize(L + V);
        float spec = pow(max(dot(N, H), 0.0), 32.0) * uSpecular;

        float attenuation = 1.0 / (1.0 + 0.09 * dist + 0.032 * dist * dist);
        float window      = pow(clamp(1.0 - pow(dist / radius, 4.0), 0.0, 1.0), 2.0);
        attenuation      *= window;

        lighting += (albedo * diff + vec3(spec)) * lightCol * attenuation;
    }

    lighting = lighting / (lighting + vec3(1.0));
    FragColor = vec4(pow(lighting, vec3(1.0 / 2.2)), 1.0);
}
