// La foto de una partida guardada: un trozo de lo que ve el ojo izquierdo, reducido y leído sin hacer esperar a la gráfica
// (sale uno o dos fotogramas después de pedirla). Todo en el hilo de GL.
#pragma once
#include <GLES3/gl3.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "data/dds.h"
#include "world/savegame.h"

namespace f3x {

class SavePicture {
public:
    explicit SavePicture(int w = f3::kSavePictureW, int h = f3::kSavePictureH) : kW(w), kH(h), kBytes(GLsizeiptr(w) * h * 4) {}
    bool busy() const { return fence_ != nullptr; }

    // color, layer: la imagen ya acabada; x, y, w, h: la parte pintada; projection: la del ojo, en columnas; format: el de color
    void take(GLuint color, int layer, int x, int y, int w, int h, const float projection[16], GLenum format) {
        if (busy() || !make(format)) return;
        // De frente, con un ángulo de unos 75 grados a lo ancho
        const float cx = 0.5f - projection[8] / 2, cy = 0.5f - projection[9] / 2;
        const float hw = 0.77f * projection[0] / 2, hh = 0.77f * float(kH) / float(kW) * projection[5] / 2;
        auto px = [](int from, int size, float at) { return from + std::clamp(int(std::lround(at * float(size))), 0, size); };
        const int x0 = px(x, w, cx - hw), x1 = px(x, w, cx + hw), y0 = px(y, h, cy - hh), y1 = px(y, h, cy + hh);
        if (x1 <= x0 || y1 <= y0) return;
        GLint read = 0, draw = 0;
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read);
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw);
        const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
        glDisable(GL_SCISSOR_TEST);
        while (glGetError() != GL_NO_ERROR) {}
        glBindFramebuffer(GL_READ_FRAMEBUFFER, source_);
        glFramebufferTextureLayer(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, color, 0, layer);
        // En dos pasos, para que cada punto sea la media de los que tapa
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo_[0]);
        glBlitFramebuffer(x0, y0, x1, y1, 0, 0, kW * 2, kH * 2, GL_COLOR_BUFFER_BIT, GL_LINEAR);
        glFramebufferTextureLayer(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, 0, 0, 0);  // la imagen es de las gafas
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo_[0]);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo_[1]);
        glBlitFramebuffer(0, 0, kW * 2, kH * 2, 0, 0, kW, kH, GL_COLOR_BUFFER_BIT, GL_LINEAR);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo_[1]);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, buffer_);
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        glReadPixels(0, 0, kW, kH, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        if (glGetError() == GL_NO_ERROR) fence_ = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
        else bad_ = true;  // esta gráfica no puede: las partidas van sin foto
        glBindFramebuffer(GL_READ_FRAMEBUFFER, GLuint(read));
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, GLuint(draw));
        if (scissor) glEnable(GL_SCISSOR_TEST);
    }

    // true una vez, cuando la foto está
    bool poll(f3::Image& out) {
        if (!fence_) return false;
        const GLenum r = glClientWaitSync(fence_, 0, 0);
        if (r == GL_TIMEOUT_EXPIRED) return false;
        glDeleteSync(fence_);
        fence_ = nullptr;
        if (r == GL_WAIT_FAILED) return false;
        glBindBuffer(GL_PIXEL_PACK_BUFFER, buffer_);
        const auto* p = static_cast<const uint8_t*>(glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, kBytes, GL_MAP_READ_BIT));
        if (p) {
            out = {};
            out.width = kW, out.height = kH;
            out.rgba.resize(size_t(kBytes));
            for (int row = 0; row < kH; ++row) std::memcpy(&out.rgba[size_t(row) * kW * 4], p + size_t(kH - 1 - row) * kW * 4, size_t(kW) * 4);
            glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
        }
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        return p != nullptr;
    }

private:
    const int kW, kH;
    const GLsizeiptr kBytes;

    bool make(GLenum format) {
        if (bad_) return false;
        if (buffer_) return true;
        GLint tex = 0, fbo = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex);
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fbo);
        glGenFramebuffers(1, &source_);
        glGenFramebuffers(2, fbo_);
        glGenTextures(2, tex_);
        for (int i = 0; i < 2; ++i) {
            glBindTexture(GL_TEXTURE_2D, tex_[i]);
            glTexStorage2D(GL_TEXTURE_2D, 1, format, i ? kW : kW * 2, i ? kH : kH * 2);
            glBindFramebuffer(GL_FRAMEBUFFER, fbo_[i]);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex_[i], 0);
            if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) bad_ = true;
        }
        glGenBuffers(1, &buffer_);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, buffer_);
        glBufferData(GL_PIXEL_PACK_BUFFER, kBytes, nullptr, GL_STREAM_READ);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        glBindTexture(GL_TEXTURE_2D, GLuint(tex));
        glBindFramebuffer(GL_FRAMEBUFFER, GLuint(fbo));
        return !bad_;
    }

    GLuint source_ = 0, fbo_[2] = {0, 0}, tex_[2] = {0, 0}, buffer_ = 0;
    GLsync fence_ = nullptr;
    bool bad_ = false;
};

}  // namespace f3x
