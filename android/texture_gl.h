// Una textura del juego, a la GPU: descomprimida o en bloques DXT, y con gamma (color) o sin ella (relieve)
#pragma once
#include <GLES3/gl3.h>

#include "data/dds.h"
#include "fx_gl.h"

namespace fxgl {

// 0: no hay imagen. bytes: lo que ocupa (aprox.)
inline GLuint uploadTexture(const f3::Image& im, size_t* bytes = nullptr) {
    if (im.width <= 0 || (im.dxt ? im.blocks.empty() : im.rgba.empty())) return 0;
    GLuint t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    if (im.dxt) {
        // DXT1, con su alfa de un bit para los recortes
        constexpr GLenum kColor[] = {0x8C4D, 0x8C4E, 0x8C4F}, kLinear[] = {0x83F1, 0x83F2, 0x83F3};
        const GLenum fmt = (im.linear ? kLinear : kColor)[im.dxt == 1 ? 0 : im.dxt == 3 ? 1 : 2];
        size_t off = 0;
        int w = im.width, h = im.height;
        for (size_t m = 0; m < im.mipSizes.size(); ++m) {
            glCompressedTexImage2D(GL_TEXTURE_2D, GLint(m), fmt, w, h, 0, GLsizei(im.mipSizes[m]), im.blocks.data() + off);
            off += im.mipSizes[m];
            w = w > 1 ? w / 2 : 1;
            h = h > 1 ? h / 2 : 1;
        }
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, GLint(im.mipSizes.size()) - 1);
        if (bytes) *bytes = im.blocks.size();
    } else {
        glTexImage2D(GL_TEXTURE_2D, 0, im.linear ? GL_RGBA8 : GL_SRGB8_ALPHA8, im.width, im.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, im.rgba.data());
        glGenerateMipmap(GL_TEXTURE_2D);
        if (bytes) *bytes = size_t(im.width) * size_t(im.height) * 4 * 4 / 3;
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    if (im.noAlpha) glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_A, GL_ZERO);  // en bloques, su alfa sale 1
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    sharpen();
    return t;
}

}  // namespace fxgl
