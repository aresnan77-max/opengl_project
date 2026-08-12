#version 460 core
// shadow_depth.frag —— 深度 pass 的片元着色器：**故意什么都不做**（L26/L28）。
//
// 深度值是光栅化阶段自动写入深度附件的，片元着色器不需要参与。
// 那为什么还要提供一个 frag？
//   * OpenGL 允许只有顶点着色器的 program（片元阶段可缺省），
//     但那样会触发不同驱动的不同行为，也无法开 alpha 裁剪。
//   * 保留一个空 frag 是最省心的做法，且给以后加 discard（做树叶等
//     带透明通道的物体的阴影）留了位置。
//
// 一个重要的性能事实：空的片元着色器让 GPU 能启用 early-Z / double-speed
// depth-only 光栅化，深度 pass 因此比想象中便宜得多。
// 一旦在这里写了 discard 或改 gl_FragDepth，这个优化立刻失效。

void main() {
    // 什么都不写。gl_FragDepth 保持默认（= gl_FragCoord.z）。
}
