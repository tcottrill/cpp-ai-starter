// SPDX-License-Identifier: MIT
#include "ui_texture_gl.h"
#include "ui_texture_rows.h"

#include "gui_gl_loader.h"
#include "sys_log.h"

#include <cstdint>
#include <unordered_set>

namespace
{
    int MipLevels(int w, int h)
    {
        int levels = 1;
        int size = w > h ? w : h;
        while (size > 1)
        {
            size >>= 1;
            ++levels;
        }
        return levels;
    }

    class GLTextureBackend final : public UITextureBackend
    {
    public:
        bool Load(const std::string& pngPath, bool nearest,
                  UITextureId& outId, int& outW, int& outH) override
        {
            UITextureImage image;
            std::string reason;
            if (!UITextureRows_Decode(pngPath, image, reason))
            {
                LOG_ERROR("UITextureGL: '%s': %s", pngPath.c_str(), reason.c_str());
                return false;
            }

            // Bottom row first: image row 0 ends up at v = 1 (FlippedV()).
            std::vector<unsigned char> scratch;
            const unsigned char* upload =
                UITextureRows_Order(image.rgba.data(), image.width, image.height, true, scratch);

            while (glGetError() != GL_NO_ERROR) {}   // drop errors that are not ours

            GLuint name = 0;
            glCreateTextures(GL_TEXTURE_2D, 1, &name);
            if (name == 0)
            {
                LOG_ERROR("UITextureGL: '%s': glCreateTextures returned no texture", pngPath.c_str());
                return false;
            }

            const int levels = nearest ? 1 : MipLevels(image.width, image.height);
            glTextureStorage2D(name, levels, GL_SRGB8_ALPHA8, image.width, image.height);

            GLint previousAlignment = 4;
            glGetIntegerv(GL_UNPACK_ALIGNMENT, &previousAlignment);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glTextureSubImage2D(name, 0, 0, 0, image.width, image.height,
                                GL_RGBA, GL_UNSIGNED_BYTE, upload);
            glPixelStorei(GL_UNPACK_ALIGNMENT, previousAlignment);

            if (nearest)
            {
                glTextureParameteri(name, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
                glTextureParameteri(name, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            }
            else
            {
                glTextureParameteri(name, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
                glTextureParameteri(name, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glGenerateTextureMipmap(name);
            }
            glTextureParameteri(name, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTextureParameteri(name, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

            const GLenum error = glGetError();
            if (error != GL_NO_ERROR)
            {
                LOG_ERROR("UITextureGL: '%s': OpenGL error 0x%04X while uploading %dx%d",
                          pngPath.c_str(), (unsigned)error, image.width, image.height);
                glDeleteTextures(1, &name);
                return false;
            }

            names_.insert(name);
            outId = (UITextureId)name;
            outW  = image.width;
            outH  = image.height;
            return true;
        }

        void Destroy(UITextureId id) override
        {
            const GLuint name = (GLuint)id;
            auto it = names_.find(name);
            if (it == names_.end())
                return;
            names_.erase(it);
            glDeleteTextures(1, &name);
        }

        bool FlippedV() const override { return true; }

    private:
        std::unordered_set<GLuint> names_;
    };
}

UITextureBackend* UITextureGL_Backend()
{
    static GLTextureBackend backend;
    return &backend;
}
