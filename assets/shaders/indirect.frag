#version 460 core
// indirect.frag —— L36/L38：简单的漫反射着色，把重点留给绘制路径本身。
//
// Stage 7 的这两课关注的是「命令怎么提交」，不是「表面怎么着色」，
// 因此这里只用一个方向光做半兰伯特（half-Lambert）着色：
// 既能看清形体，又不会因为背光面纯黑而看不出物体存在。

in vec3 vWorldPos;
in vec3 vNormal;
in vec3 vColor;

out vec4 FragColor;

uniform vec3 uCamPos;
uniform vec3 uLightDir;

void main() {
    vec3 N = normalize(vNormal);
    vec3 L = normalize(-uLightDir);

    // 半兰伯特：把 [-1,1] 的 N·L 映射到 [0,1]，背面也留一点亮度。
    float diff = 0.5 + 0.5 * dot(N, L);

    vec3 V = normalize(uCamPos - vWorldPos);
    vec3 H = normalize(L + V);
    float spec = pow(max(dot(N, H), 0.0), 48.0) * 0.35;

    vec3 color = vColor * (0.2 + 0.8 * diff) + vec3(spec);
    color = pow(color, vec3(1.0 / 2.2));
    FragColor = vec4(color, 1.0);
}
