// SPDX-License-Identifier: MIT
// texture_gl.cpp: see texture_gl.h.

#include "texture_gl.h"

#include "texture_gl_loader.h"   // provided by the program: its OpenGL 4.5 loader
#include "sys_log.h"

#include <utility>

namespace tex {

namespace {

const char* const kWho = "TextureGL";

void DropErrors()
{
    // Errors raised before this call belong to someone else. A context that is
    // lost reports an error for ever, so the loop is bounded.
    for (int i = 0; i < 64 && glGetError() != GL_NO_ERROR; ++i) {}
}

void UploadLevel0(GLuint id, int width, int height, const uint8_t* rgba)
{
    GLint previousAlignment = 4;
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &previousAlignment);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTextureSubImage2D(id, 0, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glPixelStorei(GL_UNPACK_ALIGNMENT, previousAlignment);
}

} // namespace

TextureGL::~TextureGL()
{
    Destroy();
}

TextureGL::TextureGL(TextureGL&& other) noexcept
{
    MoveFrom(other);
}

TextureGL& TextureGL::operator=(TextureGL&& other) noexcept
{
    if (this != &other) {
        Destroy();
        MoveFrom(other);
    }
    return *this;
}

void TextureGL::MoveFrom(TextureGL& other) noexcept
{
    id_ = other.id_;
    width_ = other.width_;
    height_ = other.height_;
    mipLevels_ = other.mipLevels_;
    serial_ = other.serial_;
    options_ = other.options_;
    name_ = std::move(other.name_);
    other.id_ = 0;
    other.width_ = 0;
    other.height_ = 0;
    other.mipLevels_ = 0;
    other.serial_ = 0;
    other.name_.clear();
}

bool TextureGL::Load(const std::filesystem::path& file, const Options& options)
{
    Destroy();
    Image image;
    if (!detail::ReadForUpload(file, options, image, kWho))
        return false;
    return Upload(image, options, detail::PathText(file));
}

bool TextureGL::LoadFromZip(const std::filesystem::path& zipFile, std::string_view entry, const Options& options)
{
    Destroy();
    Image image;
    std::string name;
    if (!detail::ReadForUploadFromZip(zipFile, entry, options, image, name, kWho))
        return false;
    return Upload(image, options, name);
}

bool TextureGL::LoadFromMemory(const uint8_t* fileData, size_t size, const Options& options, std::string_view name)
{
    Destroy();
    Image image;
    if (!detail::DecodeForUpload(fileData, size, options, name, image, kWho))
        return false;
    return Upload(image, options, name);
}

bool TextureGL::Create(const uint8_t* rgba, size_t byteCount, int width, int height, const Options& options,
                       std::string_view name)
{
    Destroy();
    if (!detail::PixelsValid(rgba, width, height, byteCount)) {
        LOG_ERROR("%s: '%.*s': bad pixels (%dx%d, %zu bytes; need width * height * 4)", kWho, (int)name.size(),
                  name.data(), width, height, byteCount);
        return false;
    }
    Image image;
    image.width = width;
    image.height = height;
    image.sourceChannels = 4;
    image.rgba.assign(rgba, rgba + byteCount);
    detail::PrepareForUpload(image.rgba.data(), image.width, image.height, options);
    return Upload(image, options, name);
}

bool TextureGL::Upload(const Image& image, const Options& options, std::string_view name)
{
    const std::string label(name);

    GLint maxSize = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxSize);
    if (maxSize > 0 && (image.width > maxSize || image.height > maxSize)) {
        LOG_ERROR("%s: '%s': %dx%d is larger than this GPU's limit of %d", kWho, label.c_str(), image.width,
                  image.height, (int)maxSize);
        return false;
    }

    DropErrors();

    GLuint id = 0;
    glCreateTextures(GL_TEXTURE_2D, 1, &id);
    if (id == 0) {
        LOG_ERROR("%s: '%s': glCreateTextures returned no texture", kWho, label.c_str());
        return false;
    }

    const uint32_t levels = options.mips ? MipLevelCount(image.width, image.height) : 1u;
    const GLenum format = options.colorSpace == ColorSpace::SRGB ? GL_SRGB8_ALPHA8 : GL_RGBA8;
    glTextureStorage2D(id, (GLsizei)levels, format, image.width, image.height);
    UploadLevel0(id, image.width, image.height, image.rgba.data());
    if (levels > 1)
        glGenerateTextureMipmap(id);

    const bool nearest = options.filter == Filter::Nearest;
    GLint minFilter = nearest ? GL_NEAREST : GL_LINEAR;
    if (levels > 1)
        minFilter = nearest ? GL_NEAREST_MIPMAP_NEAREST : GL_LINEAR_MIPMAP_LINEAR;
    const GLint wrap = options.wrap == Wrap::Repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE;
    glTextureParameteri(id, GL_TEXTURE_MIN_FILTER, minFilter);
    glTextureParameteri(id, GL_TEXTURE_MAG_FILTER, nearest ? GL_NEAREST : GL_LINEAR);
    glTextureParameteri(id, GL_TEXTURE_WRAP_S, wrap);
    glTextureParameteri(id, GL_TEXTURE_WRAP_T, wrap);

    const GLenum error = glGetError();
    if (error != GL_NO_ERROR) {
        LOG_ERROR("%s: '%s': OpenGL error 0x%04X while creating %dx%d", kWho, label.c_str(), (unsigned)error,
                  image.width, image.height);
        glDeleteTextures(1, &id);
        return false;
    }

    id_ = id;
    width_ = image.width;
    height_ = image.height;
    mipLevels_ = levels;
    options_ = options;
    name_ = label;
    serial_ = detail::InventoryAdd(name_, width_, height_, mipLevels_, Api::OpenGL);
    return true;
}

bool TextureGL::Update(const uint8_t* rgba, size_t byteCount)
{
    if (id_ == 0) {
        LOG_ERROR("%s: Update on an empty texture", kWho);
        return false;
    }
    if (!detail::PixelsValid(rgba, width_, height_, byteCount)) {
        LOG_ERROR("%s: '%s': Update needs %dx%d RGBA8 (%zu bytes given)", kWho, name_.c_str(), width_, height_,
                  byteCount);
        return false;
    }
    DropErrors();
    if (options_.flipRows || options_.premultiply) {
        std::vector<uint8_t> flipped(rgba, rgba + byteCount);
        detail::PrepareForUpload(flipped.data(), width_, height_, options_);
        UploadLevel0(id_, width_, height_, flipped.data());
    } else {
        UploadLevel0(id_, width_, height_, rgba);
    }
    if (mipLevels_ > 1)
        glGenerateTextureMipmap(id_);
    const GLenum error = glGetError();
    if (error != GL_NO_ERROR) {
        LOG_ERROR("%s: '%s': OpenGL error 0x%04X in Update", kWho, name_.c_str(), (unsigned)error);
        return false;
    }
    return true;
}

void TextureGL::Destroy()
{
    if (id_ != 0) {
        const GLuint id = id_;
        glDeleteTextures(1, &id);
        detail::InventoryRemove(serial_);
    }
    id_ = 0;
    width_ = 0;
    height_ = 0;
    mipLevels_ = 0;
    serial_ = 0;
    options_ = Options();
    name_.clear();
}

void TextureGL::Bind(unsigned unit) const
{
    glBindTextureUnit(unit, id_);
}

} // namespace tex
