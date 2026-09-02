#include "Framebuffer.h"
#include "Debug.h"

#include <cstdio>

namespace gfx {

Framebuffer::Framebuffer(int width, int height)
    : width_(width), height_(height) {
    glGenFramebuffers(1, &id_);
}

Framebuffer::~Framebuffer() {
    if (id_) glDeleteFramebuffers(1, &id_);
    if (depthStencilRBO_) glDeleteRenderbuffers(1, &depthStencilRBO_);
}

Framebuffer::Framebuffer(Framebuffer&& o) noexcept { *this = std::move(o); }
Framebuffer& Framebuffer::operator=(Framebuffer&& o) noexcept {
    if (this != &o) {
        if (id_) glDeleteFramebuffers(1, &id_);
        if (depthStencilRBO_) glDeleteRenderbuffers(1, &depthStencilRBO_);
        id_               = o.id_;
        depthStencilRBO_  = o.depthStencilRBO_;
        width_            = o.width_;
        height_           = o.height_;
        colorCount_       = o.colorCount_;
        o.id_             = 0;
        o.depthStencilRBO_= 0;
        o.colorCount_     = 0;
    }
    return *this;
}

void Framebuffer::attachColor(const TexturePtr& tex) {
    if (!tex || !tex->id()) return;
    if (colorCount_ >= kMaxColorAttachments) {
        std::fprintf(stderr, "[Framebuffer] 颜色附件槽已用完（上限 %d）。\n",
                     kMaxColorAttachments);
        return;
    }
    // 挂颜色附件时当前 FBO 必须处于绑定状态（bind() 已绑）
    const GLenum slot = static_cast<GLenum>(GL_COLOR_ATTACHMENT0 + colorCount_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, slot, tex->target(), tex->id(), 0);
    ++colorCount_;

    // 声明当前所有颜色附件都参与写入。glDrawBuffers 的数组下标就是
    // 片元着色器里 `layout (location = i) out` 的 i，两边靠顺序对应。
    GLenum bufs[kMaxColorAttachments];
    for (int i = 0; i < colorCount_; ++i) {
        bufs[i] = static_cast<GLenum>(GL_COLOR_ATTACHMENT0 + i);
    }
    glDrawBuffers(colorCount_, bufs);

    gfx::labelObject(GL_FRAMEBUFFER, "fbo.color", id_);
}

void Framebuffer::attachDepthTexture(const TexturePtr& tex) {
    if (!tex || !tex->id()) return;
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                           tex->target(), tex->id(), 0);
    // 阴影贴图的 FBO 只有深度附件，没有任何颜色附件。
    // 但非默认帧缓冲的 DRAW_BUFFER0 默认就是 GL_COLOR_ATTACHMENT0，
    // 引用一个不存在的附件会让完整性检查直接返回
    // GL_FRAMEBUFFER_INCOMPLETE_DRAW_BUFFER。因此必须显式声明
    // 「不写颜色、也不读颜色」—— 这是阴影贴图最常见的一个坑。
    //
    // 但如果已经挂了颜色附件（如 SSAO 需要「G-Buffer + 可采样深度」），
    // 就不能把绘制缓冲改成 NONE，否则颜色输出全部被丢弃。
    if (colorCount_ == 0) {
        glDrawBuffer(GL_NONE);
        glReadBuffer(GL_NONE);
    }
}

void Framebuffer::attachDepthCubemap(const TexturePtr& tex, int cubeFace) {
    if (!tex || !tex->id()) return;
    // 点光源阴影：深度写进立方体贴图的某一个面。把 GL_TEXTURE_CUBE_MAP_POSITIVE_X
    // 作为一层挂在 GL_DEPTH_ATTACHMENT 上。OpenGL 4.x 也支持直接把整个立方体
    // 作为分层附件（GL_TEXTURE_CUBE_MAP_ARRAY），但逐面挂载简单直观。
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                           GL_TEXTURE_CUBE_MAP_POSITIVE_X + cubeFace,
                           tex->id(), 0);
    // 只写深度，不写颜色——点光源阴影只用深度。
    if (colorCount_ == 0) {
        glDrawBuffer(GL_NONE);
        glReadBuffer(GL_NONE);
    }
}

void Framebuffer::attachDepthStencil() {
    if (depthStencilRBO_) return;
    glGenRenderbuffers(1, &depthStencilRBO_);
    glBindRenderbuffer(GL_RENDERBUFFER, depthStencilRBO_);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, width_, height_);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT,
                              GL_RENDERBUFFER, depthStencilRBO_);
    gfx::labelObject(GL_FRAMEBUFFER, "fbo.depthStencil", id_);
}

bool Framebuffer::checkComplete(const std::string& name) {
    glBindFramebuffer(GL_FRAMEBUFFER, id_);
    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        std::fprintf(stderr, "[Framebuffer] '%s' incomplete (status=0x%04X).\n",
                     name.c_str(), status);
        return false;
    }
    return true;
}

void Framebuffer::bind() const {
    glBindFramebuffer(GL_FRAMEBUFFER, id_);
    glViewport(0, 0, width_, height_);
}

void Framebuffer::unbind() const {
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void Framebuffer::blitToScreen(int srcW, int srcH) {
    glBindFramebuffer(GL_READ_FRAMEBUFFER, id_);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    glBlitFramebuffer(0, 0, srcW, srcH, 0, 0, srcW, srcH,
                      GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

}  // namespace gfx