#pragma once

#include "Texture.h"

#include <glad/gl.h>

#include <memory>

namespace gfx {

/**
 * @class Framebuffer
 * @brief RAII 封装的帧缓冲（FBO），用于离屏渲染。
 *
 * 默认情况 OpenGL 画到窗口提供的默认帧缓冲（最终到屏幕）。Framebuffer
 * 让你把渲染结果写进自己的纹理，之后那段纹理可以作为采样源（后处理、
 * 阴影、G-buffer、反射探测……）。本类持有自己的 GL 帧缓冲对象，并为
 * 可选的颜色/深度附件管理 GL 对象的所有权。
 *
 * 用法：
 * @code
 *   Framebuffer fbo(scrW, scrH);
 *   auto color = Texture::createEmpty2D(scrW, scrH, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE);
 *   fbo.attachColor(color);                 // 颜色附件（纹理由调用方持有）
 *   fbo.attachDepthStencil();               // 加一个深度+模板渲染缓冲
 *   fbo.checkComplete("my_fbo");
 *
 *   fbo.bind();   sceneShader.use(); ...    // 离屏绘制
 *   fbo.unbind();                           // 回到屏幕帧缓冲
 *   // 之后 color 纹理可当作普通纹理采样。
 * @endcode
 *
 * 也支持把深度直接存进纹理（阴影映射 L26/L27 需要）以及立方体贴图
 * 深度附件（点光源阴影 L27）。
 */
class Framebuffer {
public:
    /// 用固定尺寸创建帧缓冲对象。真正的附件由随后的 attach* 挂上。
    explicit Framebuffer(int width = 0, int height = 0);
    ~Framebuffer();

    Framebuffer(const Framebuffer&)            = delete;
    Framebuffer& operator=(const Framebuffer&) = delete;
    Framebuffer(Framebuffer&& o) noexcept;
    Framebuffer& operator=(Framebuffer&& o) noexcept;

    // --- 附件挂接 --------------------------------------------------------

    /// 把一张 2D 纹理挂成颜色附件，纹理由调用方持有。
    ///
    /// 每次调用占用下一个颜色附件槽：第一次挂到 GL_COLOR_ATTACHMENT0，
    /// 第二次挂到 GL_COLOR_ATTACHMENT1，以此类推——这就是 MRT（多渲染
    /// 目标）的搭建方式，延迟渲染的 G-Buffer 依赖它（L39 起）。
    ///
    /// 内部每次都会重新调用 glDrawBuffers 声明「当前共有几个输出」。
    /// 这一步不能省：FBO 的默认绘制缓冲只有 COLOR_ATTACHMENT0，不声明的话
    /// 片元着色器里 location = 1、2 的输出会被静默丢弃，表现为「G-Buffer
    /// 除了第一张全是黑的」，且不报任何 GL 错误。
    ///
    /// 附件槽数上限由 GL_MAX_COLOR_ATTACHMENTS 决定（规范保证至少 8）。
    void attachColor(const TexturePtr& tex);

    /// 把一张 2D 纹理挂成深度附件（用于阴影映射：阴影比较纹理）。
    void attachDepthTexture(const TexturePtr& tex);

    /// 把一张立方体贴图挂成整体深度附件（点光源阴影）。立方体纹理必须
    /// 已用 GL_DEPTH_COMPONENT 创建（见 Texture::createEmptyCubemap）。
    void attachDepthCubemap(const TexturePtr& tex, int cubeFace = 0);

    /// 加一个深度+模板渲染缓冲附件（普通离屏渲染 / 模板测试场景）。
    /// 尺寸与 FBO 构造时一致。
    void attachDepthStencil();

    // --- 状态 ------------------------------------------------------------

    /// 校验 FBO 是否完整（附件搭配合理、尺寸一致）。失败打印日志返回 false。
    bool checkComplete(const std::string& name = "framebuffer");

    /// 绑定为当前帧缓冲。
    void bind() const;

    /// 解绑回默认（屏幕）帧缓冲。
    void unbind() const;

    /// 把帧缓冲内容拷贝到目标尺寸/位置（用于 resize 或二次采样）。
    void blitToScreen(int srcW, int srcH);

    /// 通过附加深度渲染缓冲的尺寸。
    void setSize(int w, int h) { width_ = w; height_ = h; }

    [[nodiscard]] GLuint id() const { return id_; }
    [[nodiscard]] int width() const { return width_; }
    [[nodiscard]] int height() const { return height_; }

    /// 已挂接的颜色附件数量（MRT 场景下 > 1）。
    [[nodiscard]] int colorAttachmentCount() const { return colorCount_; }

private:
    static constexpr int kMaxColorAttachments = 8;

    GLuint id_ = 0;
    GLuint depthStencilRBO_ = 0;  // 可选的深度+模板渲染缓冲
    int width_ = 0;
    int height_ = 0;
    int colorCount_ = 0;          // 已占用的颜色附件槽数
};

using FramebufferPtr = std::shared_ptr<Framebuffer>;

}  // namespace gfx