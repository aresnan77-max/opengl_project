#version 460 core
// histogram_draw.vert —— L35：把 SSBO 里的直方图画成柱状图。
//
// 又一次「无 VBO 绘制」：256 根柱子 = 256 个四边形 = 1536 个顶点，
// 全部由 gl_VertexID 推导出来：
//   bar    = gl_VertexID / 6        第几根柱子
//   corner = gl_VertexID % 6        这根柱子的第几个顶点（两个三角形）
// 柱高从 SSBO 里读，于是「GPU 算出的数据」直接变成「GPU 画出的图形」，
// 中间不经过 CPU。

const int kBinCount = 256;

layout (std430, binding = 0) buffer HistogramBuffer {
    uint bins[];
};

out vec3 vColor;

uniform float uMaxBin;   // 归一化用的最大值（CPU 侧传入，避免每个顶点扫 256 次）

void main() {
    int bar    = gl_VertexID / 6;
    int corner = gl_VertexID % 6;

    // 两个三角形拼一个四边形：(0,0) (1,0) (1,1) / (0,0) (1,1) (0,1)
    vec2 offsets[6] = vec2[6](
        vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(1.0, 1.0),
        vec2(0.0, 0.0), vec2(1.0, 1.0), vec2(0.0, 1.0)
    );
    vec2 o = offsets[corner];

    float h = float(bins[bar]) / max(uMaxBin, 1.0);
    // 开方压缩动态范围：直方图常有一个极高的峰，线性显示会让其他柱子全趴平。
    h = sqrt(clamp(h, 0.0, 1.0));

    // 映射到屏幕下半部分的 NDC：x 铺满 [-1,1]，y 从 -0.95 向上长。
    float barWidth = 2.0 / float(kBinCount);
    float x = -1.0 + (float(bar) + o.x * 0.85) * barWidth;
    float y = -0.95 + o.y * h * 0.8;

    // 柱子颜色 = 它代表的亮度本身，于是横轴的含义一目了然。
    float luma = float(bar) / float(kBinCount - 1);
    vColor = mix(vec3(0.15, 0.35, 0.8), vec3(1.0, 0.95, 0.7), luma);

    gl_Position = vec4(x, y, 0.0, 1.0);
}
