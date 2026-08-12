#version 460 core
// normal_view.frag —— 法线可视化：把方向 [-1,1] 映射到颜色 [0,1]。
// 朝 +X 的面显红色、+Y 显绿色、+Z 显蓝色；颜色突变处即法线不连续处
// （比如立方体的棱边），这是检查模型法线质量最直观的办法。

in vec3 vNormal;
out vec4 FragColor;

void main() {
    vec3 n = normalize(vNormal);        // 插值后的法线不再单位化，重新归一
    FragColor = vec4(n * 0.5 + 0.5, 1.0);
}
