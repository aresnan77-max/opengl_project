#version 460 core
// skybox.frag —— 用方向向量采样立方体贴图（L21 使用）。

in vec3 vDirection;
out vec4 FragColor;

uniform samplerCube uSkybox;

void main() {
    // samplerCube 的采样参数是**方向**而非坐标：GL 内部先看这个向量
    // 三个分量里绝对值最大的那个，据此选出 6 个面中的一个，
    // 再把另两个分量归一化成该面上的 2D 坐标。整个过程由硬件完成。
    // 方向不需要归一化 —— 只有比例关系有意义。
    FragColor = texture(uSkybox, vDirection);
}
