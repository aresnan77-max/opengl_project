#version 460 core
// bloom_blur.frag —— L41：两趟分离式高斯模糊（separable Gaussian blur）。
//
// ## 为什么要分成横竖两趟
// 一个 N×N 的二维高斯核需要 N² 次采样。但高斯函数是可分离的：
//     G(x, y) = G(x) · G(y)
// 于是「先横着模糊一遍，再把结果竖着模糊一遍」得到的结果与二维核完全
// 等价，采样次数从 N² 降到 2N。
//   9×9 核：81 次 → 18 次，快 4.5 倍
//   33×33 核：1089 次 → 66 次，快 16 倍
// 核越大收益越大，所以几乎所有实时高斯模糊都是分离式的。这个 pass 靠
// uHorizontal 开关决定这一趟走哪个方向，同一份代码跑两遍。
//
// ## ping-pong（乒乓）缓冲
// 一趟模糊要读整张图、写整张图，而 OpenGL 不允许同一张纹理同时作为
// 采样源和渲染目标（结果未定义，通常表现为花屏或驱动直接丢弃写入）。
// 所以要准备两张纹理 A、B 轮流用：A→B、B→A、A→B……这就是 ping-pong。
// 想要更宽的光晕就多来几个来回，每个来回叠加两趟模糊的半径。
//
// ## 顺带一提：这不是最快的写法
// 更现代的 bloom 用「逐级降采样金字塔 + 逐级升采样相加」（COD:AW 那套），
// 一次 downsample 就等效于一大片模糊，光晕能铺满全屏而采样数极少。
// 本课用经典 ping-pong 高斯，因为它把「分离卷积」和「乒乓缓冲」这两个
// 通用手法讲得最清楚。

in vec2 vUV;
out vec4 FragColor;

uniform sampler2D uSourceTex;
uniform bool uHorizontal;

// 5-tap 高斯权重（σ ≈ 2 的归一化半核）。中心权重最大，两侧对称衰减。
// 权重之和 = 0.227027 + 2×(0.1945946 + 0.1216216 + 0.054054 + 0.016216) = 1.0
// 这一点很重要：权重不归一化，模糊会顺带把画面整体变亮或变暗。
const float kWeights[5] = float[](0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216);

void main() {
    // 采样步长取一个纹素。注意这里用的是**本纹理**的尺寸——bloom 链跑在
    // 半分辨率上，一个纹素等于屏幕上两个像素，所以同样的 5-tap 核在屏幕上
    // 的覆盖范围自动翻倍。这既省一半带宽，又让光晕更宽，一举两得。
    const vec2 texelSize = 1.0 / vec2(textureSize(uSourceTex, 0));
    const vec2 dir = uHorizontal ? vec2(texelSize.x, 0.0) : vec2(0.0, texelSize.y);

    vec3 result = texture(uSourceTex, vUV).rgb * kWeights[0];
    for (int i = 1; i < 5; ++i) {
        const vec2 offset = dir * float(i);
        result += texture(uSourceTex, vUV + offset).rgb * kWeights[i];
        result += texture(uSourceTex, vUV - offset).rgb * kWeights[i];
    }
    FragColor = vec4(result, 1.0);
}
