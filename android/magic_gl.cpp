#include "magic_gl.h"

#include "data/game_files.h"
#include "log.h"
#include "texture_gl.h"

namespace fxgl {
GLuint Magic::texture(const std::string& path) {
    if (!white_) {
        const uint8_t one[4] = {255, 255, 255, 255};
        glActiveTexture(GLenum(GL_TEXTURE0 + kMagicUnit));
        glGenTextures(1, &white_);
        glBindTexture(GL_TEXTURE_2D, white_);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, one);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glActiveTexture(GL_TEXTURE0);
    }
    if (path.empty() || !data) return white_;
    const auto it = textures_.find(path);
    if (it != textures_.end()) return it->second;
    GLuint t = 0;
    std::vector<uint8_t> bytes;
    f3::Image im;
    if (data->read(path, bytes) && f3::decodeDds(bytes.data(), bytes.size(), im, 256)) {
        glActiveTexture(GLenum(GL_TEXTURE0 + kMagicUnit));
        t = uploadTexture(im);
        glActiveTexture(GL_TEXTURE0);
    }
    return textures_[path] = t ? t : white_;
}
}  // namespace fxgl
