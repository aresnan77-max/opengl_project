#version 460 core
// gbuffer_debug.frag —— L39：把 G-Buffer 的各个通道直接显示出来。
//
// 这是延迟渲染开发中最重要的调试手段。延迟管线是多 pass 的，画面出错时
// 光看最终结果根本判断不出是哪一步坏了。把 G-Buffer 逐张看一遍，问题
// 立刻定位：
//   位置图花屏/断层  → 格式精度不够（用了 RGBA8）或没写 alpha 标记
//   法线图全黑       → 忘了 glDrawBuffers 声明多输出，location 1 被丢弃
//   法线图有硬边     → 法线矩阵没传对（非等比缩放下用了 mat3(model)）
//   颜色图正常但最终画面黑 → 问题在光照 pass，不在几何 pass

in vec2 vUV;
out vec4 FragColor;

uniform sampler2D gPosition;
uniform sampler2D gNormal;
uniform sampler2D gAlbedoSpec;

uniform int   uChannel;    // 0=位置 1=法线 2=颜色 3=高光
uniform float uPosScale;   // 位置的显示缩放：世界坐标远超 [0,1]，得压回来

void main() {
    vec3 color;

    if (uChannel == 0) {
        // 世界坐标可以是任意大的正负数，直接显示会整片过曝。
        // 这里映射到 [0,1] 只为了看清结构，不代表真实数值。
        color = texture(gPosition, vUV).rgb * uPosScale + 0.5;
    } else if (uChannel == 1) {
        // 法线在 [-1,1]，用常见的 *0.5+0.5 映射成颜色。
        color = texture(gNormal, vUV).rgb * 0.5 + 0.5;
    } else if (uChannel == 2) {
        color = texture(gAlbedoSpec, vUV).rgb;
    } else {
        // 高光强度存在 alpha 通道里，取出来当灰度看。
        color = vec3(texture(gAlbedoSpec, vUV).a);
    }

    FragColor = vec4(color, 1.0);
}
