// El calor de las gafas y el reloj de la GPU, para el registro. Las funciones son de Android 11 y 12, y la app admite el 10: se
// buscan al arrancar. Preguntar puede tardar, así que lo hace un hilo aparte.
#pragma once
#include <dlfcn.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <thread>

#include "log.h"

// El reloj de la GPU ahora; 0, si el sistema no deja leerlo
inline float gpuMhz() {
    long hz = 0;
    if (FILE* f = std::fopen("/sys/class/kgsl/kgsl-3d0/devfreq/cur_freq", "r")) {
        if (std::fscanf(f, "%ld", &hz) != 1) hz = 0;
        std::fclose(f);
    }
    return float(double(hz) * 1e-6);
}

class Thermal {
public:
    // Se puede llamar en cada fotograma: lo mira cada 10 s y apunta una línea cada 30
    void note(double now) {
        if (now < next_ || busy().exchange(true)) return;
        next_ = now + 10;
        std::thread([tell = turn_++ % 3 == 0] {
            read(tell);
            busy() = false;
        }).detach();
    }

    // Lo último leído: qué parte de lo que aguantan (NAN, no se sabe), qué aviso da el sistema y cuántas lecturas van
    static std::atomic<float>& used() { static std::atomic<float> v{NAN}; return v; }
    static std::atomic<int>& warning() { static std::atomic<int> v{-1}; return v; }
    static std::atomic<int>& reads() { static std::atomic<int> v{0}; return v; }

private:
    static std::atomic<bool>& busy() {
        static std::atomic<bool> b{false};
        return b;
    }
    static void read(bool tell) {
        using Acquire = void* (*)();
        using Status = int (*)(void*);
        using Headroom = float (*)(void*, int);
        static void* lib = dlopen("libandroid.so", RTLD_NOW);
        static const auto acquire = lib ? reinterpret_cast<Acquire>(dlsym(lib, "AThermal_acquireManager")) : nullptr;
        static const auto status = lib ? reinterpret_cast<Status>(dlsym(lib, "AThermal_getCurrentThermalStatus")) : nullptr;
        static const auto headroom = lib ? reinterpret_cast<Headroom>(dlsym(lib, "AThermal_getThermalHeadroom")) : nullptr;
        static void* manager = acquire ? acquire() : nullptr;
        const int level = manager && status ? status(manager) : -1;
        const float used = manager && headroom ? headroom(manager, 0) : NAN;
        Thermal::used() = used, warning() = level, ++reads();
        if (!tell) return;
        const float mhz = gpuMhz();
        char heat[32] = "sin dato", clock[32] = "sin dato";
        if (std::isfinite(used)) std::snprintf(heat, sizeof heat, "%.0f %%", 100 * double(used));
        if (mhz > 0) std::snprintf(clock, sizeof clock, "%.0f MHz", double(mhz));
        F3LOG(ANDROID_LOG_INFO, "calor: aviso %d (0: ninguno), %s del límite; reloj de la GPU: %s", level, heat, clock);
    }
    double next_ = 0;
    int turn_ = 0;
};
