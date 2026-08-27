# 插槽（纹理单元）：GPU 上数量固定的“取图工位”
## 先回答最核心的疑问：为什么要有插槽？
设想一个 fragment shader 要同时用 3 张贴图（漫反射、法线、阴影）：
```glsl
uniform sampler2D uDiffuse;
uniform sampler2D uNormal;
uniform sampler2D uShadow;
```
问题来了——**这三个 sampler 怎么知道各自去内存里读哪张图？**
OpenGL 的答案是：不直接传“纹理对象指针”，而是用一套**编号寻址**机制：
```
sampler 变量存的其实是个整数(编号)
        ↓
编号指向某个"纹理单元"(texture unit, 即插槽)
        ↓
该插槽上当前绑定的纹理对象就是数据来源
```
类比电视频道：**shader 是观众，只说“我看 8 频道”；CPU 是电视台，决定 8 频道播什么内容**。两边靠频道号解耦。
## 插槽的真实结构：两层
这是最容易糊涂的地方——每个单元内部不是一张图的位置，而是**一组按目标类型分的槽位**：
```
                        15 号单元                          ...
┌──────────────────────────────────────┐
│ GL_TEXTURE_2D     槽位: [ 🖼 texWall ]│ ← glBindTexture(GL_TEXTURE_2D,...) 只动这格
│ GL_TEXTURE_CUBE   槽位: [ 空 ]        │ ← 绑 cubemap 时动这格
│ GL_TEXTURE_3D     槽位: [ 空 ]        │
│ GL_TEXTURE_ARRAY  槽位: [ 空 ]        │
└──────────────────────────────────────┘
      ↑ 整个"当前操作哪个单元"由
        glActiveTexture() 这个全局开关决定
```
所以一次绑定要同时指定两个信息：

| 函数 | 决定 | 类比 |
|------|------|------|
| `glActiveTexture(GL_TEXTURE2)` | 操作**几号工位** | 走到 2 号机台前 |
| `glBindTexture(GL_TEXTURE_2D, tex)` | 把什么放进该工位的**哪种槽** | 把一卷胶片装进“2D 放映口” |
> 为什么这么绕？历史原因：OpenGL 早期整个上下文只有一张纹理，后来支持多纹理时 API 已经定型，只能用“全局激活 + 局部绑定”的方式打补丁。Vulkan/D3D12 就没有这种别扭的全局状态了。
## 数量是有限的硬指标
```cpp
GLint n;
glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS, &n);  
// 典型值: 32~192（现代显卡远超教程所需）
```
单个着色器阶段还有各自的限额（如 `GL_MAX_TEXTURE_IMAGE_UNITS` 通常 ≥16）。普通项目碰不到上限，但做延迟渲染、多张阴影贴图叠加时要注意。
## 关键特性：绑定是持久的，这是个双刃剑
插槽状态**不会因为换 shader、换帧而重置**：
```cpp
// 帧A: 
glActiveTexture(GL_TEXTURE0);
glBindTexture(GL_TEXTURE_2D, texBrick);   // 0号绑上砖墙
// 帧B: 画另一个物体
// 忘了重新绑定？0 号上还是砖墙！程序不报错，只是贴图错了
```
好处是：连续画 100 个用同一张贴图的物体，只需绑一次；坏处是产生“幽灵 bug”——画面错但你逐行检查当前代码找不到原因，得往更早的状态里翻。
实战经验：每个物体绘制前显式绑好自己需要的所有纹理，不依赖上一残留。
## 经典坑：读和写撞车（Shadow Map 反馈环）
把同一张纹理**同时**作为 FBO 输出目标 + sampler 输入来读，结果未定义：
```
fragment shader 读 5号单元的深度图 ──┐
                                      ├── 同一张纹理！❌
FBO 渲染正往这张深度图里写 ──────────┘
```
正确做法是分两趟 pass，中间切换绑定。以后学到阴影映射时这是必踩的点，先留个印象。
## 实际工程中的典型用法
```cpp
void Draw(const Mesh& mesh, const Material& mat) {
    glUseProgram(mat.program);
    // 每个材质占用固定的单元规划，形成约定：
    //   0号=漫反射  1号=法线  2号=高光贴图
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, mat.diffuse);
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, mat.normal);
    glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, mat.specular);
    // sampler→编号的连线在材质初始化时设过一次即可:
    // glUniform1i(locDiffuse,0); glUniform1i(locNormal,1); ...
    mesh.Draw();
}
```
团队协作中一般会规定好“几号单元放什么类型贴图”，全引擎统一，避免每个 shader 各搞一套。
## 展望：插槽模式的演进（了解即可）
| 技术 | 思路 |
|------|------|
| **Bindless Texture** (`ARB_bindless_texture`) | 拿到 64 位句柄直接当 uniform 传给 shader，绕开单元编号 |
| **Vulkan Descriptor Set** | 把“打包好的一组资源引用”作为整体绑定，本质是把插槽概念抽成显式的描述符表 |
| **D3D12 Descriptor Heap** | 同上，描述符堆 |
也就是说**“CPU 解耦地提供资源引用、GPU 按索引取用”这个思想没变**，只是新 API 把隐式全局状态变成了显式管理的数据结构。现在理解透纹理单元，之后学 Vulkan 会觉得无比亲切。
一句话总结：**插槽是 CPU 与 GPU 之间传递纹理数据的“信箱”——shader 按编号投信取件，CPU 负责往对应编号的信箱里放入正确的纹理。**
