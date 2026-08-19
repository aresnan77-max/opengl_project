#version 460 core
// emissive_mrt.frag —— L41：在延迟管线里画自发光物体（发光的灯泡）。
//
// 延迟渲染的光照 pass 只处理 G-Buffer 里的表面。可自发光物体（灯泡、
// 屏幕、岩浆、粒子）没有「被照亮」这回事，它自己就是光源，塞进 G-Buffer
// 反而会被当成普通表面去算漫反射。
//
// 标准做法是：光照 pass 之后，把 G-Buffer 的深度拷进 HDR 帧缓冲，再用
// 前向方式把自发光物体画上去。深度拷贝这一步不能省，否则灯泡会盖住
// 挡在它前面的几何。
//
// 关键点：此刻 HDR 帧缓冲挂着**两个**颜色附件（场景色 + 亮部），所以这个
// 片元着色器必须两个都写。只声明 location 0 的话，location 1 那张亮部图
// 在灯泡覆盖的像素上会留着上一 pass 的内容——具体是什么值由驱动决定，
// 属于未定义行为。这类「少写一个 MRT 输出」的疏漏不会报任何错误，只会让
// 画面在不同显卡上表现不一致，是 MRT 用法里最隐蔽的坑。
//
// 灯泡的颜色远大于 1（HDR），亮部图直接原样输出——它必然超过泛光阈值，
// 于是灯泡周围自然长出光晕。这就是 bloom 最经典的展示对象。

layout (location = 0) out vec4 FragColor;
layout (location = 1) out vec4 BrightColor;

uniform vec3 uEmissive;

void main() {
    FragColor   = vec4(uEmissive, 1.0);
    BrightColor = vec4(uEmissive, 1.0);
}
