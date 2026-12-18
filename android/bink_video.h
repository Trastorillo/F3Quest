// Vídeos del juego (Data/Video/*.bik) con FFmpeg (solo Bink, LGPL: third_party/ffmpeg_7.1.1_bink).
// Un hilo lee el fichero y decodifica por delante: imágenes YUV 4:2:0 a una cola corta y sonido a una cola de PCM.
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct AVPacket;

namespace f3v {

struct Frame {
    double time = 0;        // s desde el principio
    int width = 0, height = 0;
    std::vector<uint8_t> y, u, v;  // planos seguidos, sin relleno (u y v a la mitad)
};

class BinkVideo {
public:
    BinkVideo();
    ~BinkVideo();
    // fd: el fichero abierto (se queda con él y lo cierra). Empieza a decodificar enseguida.
    bool open(int fd, std::string* error = nullptr);
    void close();

    int width() const { return width_; }
    int height() const { return height_; }
    double duration() const { return duration_; }
    int audioRate() const { return audioRate_; }  // 0: sin sonido
    int audioChannels() const { return audioChannels_; }

    // La imagen que toca a los t segundos (la última cuyo tiempo ya ha llegado). false: ninguna nueva.
    bool frameAt(double t, Frame& out);
    // PCM entrelazado de 16 bits ya decodificado (hasta frames tramos). Devuelve los copiados.
    size_t readAudio(int16_t* out, size_t frames);
    // Se ha acabado de decodificar y ya no quedan imágenes por mostrar
    bool finished() const;
    bool decodingDone() const { return done_; }

private:
    void readLoop();   // lee el fichero, decodifica el sonido y deja los paquetes de imagen
    void videoLoop();  // decodifica la imagen
    struct Impl;
    std::unique_ptr<Impl> d_;
    std::thread thread_, videoThread_;
    std::atomic<bool> stop_{false}, done_{false};
    mutable std::mutex mu_;
    std::condition_variable cv_;
    std::deque<Frame> frames_;
    std::deque<int16_t> audio_;
    std::deque<AVPacket*> packets_;  // imagen por decodificar (unos segundos por delante)
    bool readDone_ = false;
    int width_ = 0, height_ = 0, audioRate_ = 0, audioChannels_ = 0;
    double duration_ = 0;
};

}  // namespace f3v
