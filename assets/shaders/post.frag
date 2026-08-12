#version 460 core
// post.frag —— 后处理效果集合（L20 使用）。
//
// 输入是上一 pass 离屏渲染出来的整张画面（uScene），
// 输出直接就是屏幕像素。这类「对着一张图逐像素算」的 pass
// 就是所谓的**屏幕空间效果**（screen-space effect），
// Bloom / SSAO / FXAA / 色调映射全都是这个套路。
//
// uEffect:
//   0 原图      1 反相     2 灰度（按感知亮度加权）
//   3 3x3 核：锐化           4 3x3 核：边缘检测
//   5 3x3 核：高斯模糊       6 色差 + 暗角（镜头模拟）

in vec2 vUV;
out vec4 FragColor;

uniform sampler2D uScene;
uniform int   uEffect;
uniform vec2  uTexelSize;   // 1.0 / 纹理分辨率，卷积采样邻居用
uniform float uTime;

// --- 3x3 卷积核 -------------------------------------------------------------
// 卷积（convolution）：把当前像素与周围 8 个像素按一组权重加权求和。
// 权重矩阵不同，效果就不同 —— 这是图像处理最基础的工具。
// 注意 uTexelSize：采样邻居必须按「一个纹素的 UV 距离」偏移，
// 直接写 0.01 这种魔法数字会让效果随分辨率变化。
vec3 convolve(float kernel[9]) {
    vec3 sum = vec3(0.0);
    int  idx = 0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            vec2 offset = vec2(float(x), float(y)) * uTexelSize;
            sum += texture(uScene, vUV + offset).rgb * kernel[idx];
            ++idx;
        }
    }
    return sum;
}

void main() {
    vec3 color = texture(uScene, vUV).rgb;

    if (uEffect == 1) {
        // 反相：最简单的逐像素运算。
        color = 1.0 - color;

    } else if (uEffect == 2) {
        // 灰度：人眼对绿色最敏感、蓝色最不敏感，
        // 所以用这组感知权重而不是简单的 (r+g+b)/3。
        float lum = dot(color, vec3(0.2126, 0.7152, 0.0722));
        color = vec3(lum);

    } else if (uEffect == 3) {
        // 锐化：中心权重放大、四周取负，放大局部对比度。
        float k[9] = float[9](
            -1.0, -1.0, -1.0,
            -1.0,  9.0, -1.0,
            -1.0, -1.0, -1.0);
        color = convolve(k);

    } else if (uEffect == 4) {
        // 边缘检测（拉普拉斯算子）：权重和为 0，
        // 所以平坦区域输出 0（黑），只有颜色突变处才亮起来。
        float k[9] = float[9](
             1.0,  1.0,  1.0,
             1.0, -8.0,  1.0,
             1.0,  1.0,  1.0);
        color = convolve(k);

    } else if (uEffect == 5) {
        // 高斯模糊：权重按距离衰减，且总和为 1（保持整体亮度不变）。
        float k[9] = float[9](
            1.0/16.0, 2.0/16.0, 1.0/16.0,
            2.0/16.0, 4.0/16.0, 2.0/16.0,
            1.0/16.0, 2.0/16.0, 1.0/16.0);
        color = convolve(k);

    } else if (uEffect == 6) {
        // 镜头模拟：色差（RGB 三通道按不同强度向外偏移）+ 暗角。
        vec2  dir    = vUV - vec2(0.5);
        float amount = 0.004 * (1.0 + 0.35 * sin(uTime));
        color.r = texture(uScene, vUV + dir * amount).r;
        color.g = texture(uScene, vUV).g;
        color.b = texture(uScene, vUV - dir * amount).b;
        // 暗角：离画面中心越远越暗。
        float vignette = smoothstep(0.85, 0.25, length(dir));
        color *= mix(0.45, 1.0, vignette);
    }

    FragColor = vec4(color, 1.0);
}
