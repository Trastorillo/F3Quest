// Vídeos en las gafas: una pantalla de cine delante del jugador, con el mundo apagado, y el sonido por el canal de la
// música. A o el gatillo lo saltan (pasado el primer segundo).
#pragma once
#include <GLES3/gl3.h>
#include <openxr/openxr.h>

#include <functional>
#include <memory>

namespace f3v {
class BinkVideo;
struct Frame;
}

class VideoVr {
public:
    VideoVr();
    ~VideoVr();
    // fd: el .bik abierto. done: al acabar o saltarlo. false si no se puede reproducir (done no se llama).
    bool start(int fd, std::function<void()> done);
    bool active() const { return video_ != nullptr; }
    // Cada fotograma: head en el espacio STAGE. skip: A o gatillo pulsado ahora.
    void update(const XrPosef& head, bool skip);
    // eyeVp: proyección · vista del ojo en el espacio STAGE
    void draw(const float eyeVp[16]);

private:
    void finish();
    void upload(const f3v::Frame& f);
    std::shared_ptr<f3v::BinkVideo> video_;
    std::function<void()> done_;
    double start_ = -1;   // reloj (s) cuando empezó a sonar; < 0 todavía no
    bool skipLatched_ = true;
    bool anchored_ = false;
    float anchor_[3] = {0, 0, 0}, yaw_ = 0;
    GLuint prog_ = 0, vao_ = 0, tex_[3] = {0, 0, 0};
    GLint uMvp_ = -1;
    int texW_ = 0, texH_ = 0;
    bool hasFrame_ = false;
};
