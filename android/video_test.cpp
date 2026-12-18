// Prueba de los vídeos sin las gafas puestas: adb push y ejecutar con LD_LIBRARY_PATH apuntando a las de FFmpeg.
//   f3videotest <fichero.bik> <salida.ppm> [segundo]
// Decodifica el vídeo entero tan rápido como puede, cuenta imágenes y sonido, y guarda la imagen de ese segundo.
#include <fcntl.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

#include "bink_video.h"

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    const double at = argc > 3 ? std::atof(argv[3]) : 1.0;
    f3v::BinkVideo v;
    std::string err;
    if (!v.open(::open(argv[1], O_RDONLY), &err)) {
        std::printf("error: %s\n", err.c_str());
        return 1;
    }
    std::printf("%dx%d, %.2f s, sonido %d Hz x%d\n", v.width(), v.height(), v.duration(), v.audioRate(), v.audioChannels());
    const auto t0 = std::chrono::steady_clock::now();
    int frames = 0;
    size_t samples = 0;
    double last = -1;
    bool saved = false;
    std::vector<int16_t> buf(48000);
    while (!v.finished()) {
        f3v::Frame f;
        if (v.frameAt(1e9, f) && !f.y.empty()) {  // todas, en cuanto estén
            ++frames;
            last = f.time;
            if (!saved && f.time >= at) {
                FILE* o = std::fopen(argv[2], "wb");
                std::fprintf(o, "P6\n%d %d\n255\n", f.width, f.height);
                for (int y = 0; y < f.height; ++y)
                    for (int x = 0; x < f.width; ++x) {
                        const float Y = (f.y[size_t(y * f.width + x)] - 16) * 1.164f;
                        const size_t ci = size_t((y / 2) * ((f.width + 1) / 2) + x / 2);
                        const float U = f.u[ci] - 128.0f, V = f.v[ci] - 128.0f;
                        auto c = [](float k) { return (unsigned char)(k < 0 ? 0 : k > 255 ? 255 : k); };
                        unsigned char px[3] = {c(Y + 1.596f * V), c(Y - 0.392f * U - 0.813f * V), c(Y + 2.017f * U)};
                        std::fwrite(px, 1, 3, o);
                    }
                std::fclose(o);
                saved = true;
            }
        }
        samples += v.readAudio(buf.data(), buf.size() / 2);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    samples += v.readAudio(buf.data(), buf.size() / 2);
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("imágenes %d (última a %.2f s), sonido %.2f s, decodificado en %.2f s (%.0f imágenes/s)\n", frames, last,
                v.audioRate() ? double(samples) / v.audioRate() : 0.0, secs, frames / secs);
    return saved ? 0 : 3;
}
