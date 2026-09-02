#pragma once

#include <glad/gl.h>

#include <memory>
#include <string>

namespace gfx {

/**
 * @class Texture
 * @brief 基于 stb_image 加载的 RAII 2D / 立方体贴图（cubemap）纹理。
 *
 * 覆盖常见用法：从文件加载（PNG/JPG/HDR 类）、创建 GL 纹理、配置
 * 环绕/过滤方式并上传。也支持手工创建（glTexImage2D），用于程序化
 * 纹理/渲染目标。
 *
 * 立方体贴图从一个目录下的 6 张面图加载（px, nx, py, ny, pz, nz）。
 */
class Texture {
public:
    enum class Type { Texture2D, Cubemap };

    Texture() = default;
    Texture(GLenum target);

    ~Texture();
    Texture(const Texture&)            = delete;
    Texture& operator=(const Texture&) = delete;
    Texture(Texture&& o) noexcept { *this = std::move(o); }
    Texture& operator=(Texture&& o) noexcept {
        if (this != &o) {
            if (id_) glDeleteTextures(1, &id_);
            id_     = o.id_;
            target_ = o.target_;
            type_   = o.type_;
            unit_   = o.unit_;
            o.id_   = 0;
        }
        return *this;
    }

    /// 从磁盘文件加载一张 2D 纹理。
    static std::shared_ptr<Texture> loadFromFile(const std::string& path,
                                                 bool srgb = true,
                                                 bool generateMipmaps = true);

    /// 加载 6 面立方体贴图。@faces 依次为 [px, nx, py, ny, pz, nz] 的文件名。
    static std::shared_ptr<Texture> loadCubemap(const std::string& directory,
                                                const std::string (&faces)[6]);

    /// 创建空纹理（用于 FBO 颜色附件或程序化填充）。
    static std::shared_ptr<Texture> createEmpty2D(int width, int height,
                                                  GLenum internalFormat,
                                                  GLenum format,
                                                  GLenum type);

    /// 创建空立方体贴图（用于环境 cubemap 卷积 / 点光源深度阴影）。
    static std::shared_ptr<Texture> createEmptyCubemap(int size,
                                                       GLenum internalFormat,
                                                       GLenum format,
                                                       GLenum type);

    /// 绑定到指定纹理单元（默认为 0）。
    void bind(GLuint unit = 0) const;

    /// 解绑（在当前激活单元上绑定 0）。
    void unbind() const;

    [[nodiscard]] GLuint  id()     const { return id_; }
    [[nodiscard]] GLenum  target() const { return target_; }
    [[nodiscard]] int     width()  const { return width_; }
    [[nodiscard]] int     height() const { return height_; }

private:
    GLuint  id_     = 0;
    GLenum  target_ = GL_TEXTURE_2D;
    Type    type_   = Type::Texture2D;
    mutable GLuint unit_ = 0;
    int     width_  = 0;
    int     height_ = 0;
};

using TexturePtr = std::shared_ptr<Texture>;

}  // namespace gfx
