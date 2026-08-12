#version 460 core
// combined.frag —— L28：法线贴图 + 定向光阴影的组合片元着色器。
//
// 这门课不引入新算法，而是把两套已经学过的技术拼在一起，
// 并处理它们**相遇时**才会暴露的问题。三个关键点：
//
// 1. 两种法线各司其职：
//    · 着色法线 N = TBN * 贴图法线  —— 用于漫反射/高光（要高频细节）。
//    · 几何法线 Ngeom               —— 用于阴影 bias（要平滑，避免 acne 抖动）。
//    如果偷懒用扰动后的 N 去算斜率 bias，凹凸会让 bias 逐像素乱跳，
//    在平坦区域制造出本不该有的条纹。
//
// 2. 阴影只遮蔽**直接光**：
//    最终 = ambient + (1 - shadow) * (diffuse + specular)
//    法线贴图同时影响 diffuse 和 specular，于是阴影边缘之外的凹凸细节
//    依然清晰 —— 两种效果叠加而不互相抹除。
//
// 3. 视觉验证点（这门课最该关注的）：
//    · 关掉法线贴图，只留阴影：墙是平的，但有大块投影。
//    · 关掉阴影，只留法线贴图：墙有凹凸细节，但没有物体投影。
//    · 两个都开：既有大尺度的遮挡，又有小尺度的凹凸 —— 这才是完整的表面。
//    真实感来自**多个尺度的明暗线索叠加**，这就是本阶段的总结。

in VS_OUT {
    vec3 fragPos;
    vec2 uv;
    vec3 normalGeom;
    mat3 TBN;
    vec4 lightSpacePos;
} fs_in;

out vec4 FragColor;

uniform sampler2D uNormalMap;   // 单元 0
uniform sampler2D uHeightMap;   // 单元 1（当 albedo 遮罩用）
uniform sampler2D uShadowMap;   // 单元 2

uniform vec3 uLightDir;         // 指向光源（世界空间，已归一化）
uniform vec3 uLightColor;
uniform vec3 uViewPos;

uniform bool  uUseNormalMap;    // 开关：法线贴图
uniform bool  uUseShadow;       // 开关：阴影
uniform int   uPCFRadius;
uniform float uBiasScale;

float computeShadow(vec3 Ngeom, vec3 L) {
    vec3 proj = fs_in.lightSpacePos.xyz / fs_in.lightSpacePos.w;
    proj = proj * 0.5 + 0.5;
    if (proj.z > 1.0) return 0.0;

    // 用**几何法线**算斜率 bias（不是扰动后的 N）。
    float bias = max(0.05 * (1.0 - dot(Ngeom, L)), 0.005) * uBiasScale;

    vec2 texelSize = 1.0 / vec2(textureSize(uShadowMap, 0));
    float shadow = 0.0, samples = 0.0;
    for (int x = -uPCFRadius; x <= uPCFRadius; ++x) {
        for (int y = -uPCFRadius; y <= uPCFRadius; ++y) {
            float closest = texture(uShadowMap, proj.xy + vec2(x, y) * texelSize).r;
            shadow  += (proj.z - bias > closest) ? 1.0 : 0.0;
            samples += 1.0;
        }
    }
    return shadow / samples;
}

void main() {
    float h = texture(uHeightMap, fs_in.uv).r;
    vec3 albedo = mix(vec3(0.42, 0.40, 0.38), vec3(0.62, 0.26, 0.18),
                      smoothstep(0.3, 0.6, h));

    vec3 Ngeom = normalize(fs_in.normalGeom);

    // 着色法线：开了法线贴图就用扰动后的，否则退回几何法线。
    vec3 N = Ngeom;
    if (uUseNormalMap) {
        vec3 tn = texture(uNormalMap, fs_in.uv).rgb * 2.0 - 1.0;
        N = normalize(fs_in.TBN * tn);
    }

    vec3 L = normalize(uLightDir);
    vec3 V = normalize(uViewPos - fs_in.fragPos);
    vec3 H = normalize(L + V);

    // 阴影因子：bias 用几何法线，遮蔽判定与法线贴图无关。
    float shadow = uUseShadow ? computeShadow(Ngeom, L) : 0.0;

    vec3  ambient  = 0.16 * albedo;
    float diff     = max(dot(N, L), 0.0);
    vec3  diffuse  = diff * albedo * uLightColor;
    float spec     = pow(max(dot(N, H), 0.0), 48.0);
    vec3  specular = 0.3 * spec * uLightColor;

    FragColor = vec4(ambient + (1.0 - shadow) * (diffuse + specular), 1.0);
}
