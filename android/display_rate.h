// La pantalla de las gafas a 72 o a 90 Hz (XR_FB_display_refresh_rate), en caliente. A 90 hay un 20 % menos de tiempo por
// imagen, así que además se pide a la GPU un nivel alto y sostenido (XR_EXT_performance_settings). A 72, uno moderado, para que
// se caliente menos. Pero el moderado no es solo el mínimo, también pone techo: en las Quest 3 no pasa de 545 MHz, y el alto llega
// a 599. Fuera, en Quality, la gráfica iba al 97 % clavada en 545 y no llegaba a los 36. Por eso, a 72, follow() pide el alto
// mientras va justa y vuelve al moderado cuando le sobra un buen rato.
#pragma once
#include <openxr/openxr.h>

#include <cmath>
#include <vector>

class DisplayRate {
public:
    void init(XrInstance instance, XrSession session, bool rates, bool levels) {
        session_ = session;
        auto get = [&](const char* name, auto& fn) { if (XR_FAILED(xrGetInstanceProcAddr(instance, name, reinterpret_cast<PFN_xrVoidFunction*>(&fn)))) fn = nullptr; };
        if (levels) get("xrPerfSettingsSetPerformanceLevelEXT", level_);
        PFN_xrEnumerateDisplayRefreshRatesFB list = nullptr;
        if (rates) get("xrEnumerateDisplayRefreshRatesFB", list), get("xrRequestDisplayRefreshRateFB", request_), get("xrGetDisplayRefreshRateFB", now_);
        uint32_t n = 0;
        if (list && XR_SUCCEEDED(list(session, 0, &n, nullptr))) {
            offered.resize(n);
            if (XR_FAILED(list(session, n, &n, offered.data()))) n = 0;
            offered.resize(n);
        }
    }
    float current() const { float hz = 0; return now_ && XR_SUCCEEDED(now_(session_, &hz)) ? hz : 0; }
    // Se puede llamar en cada fotograma: solo pide cuando cambia. true: ha pedido algo (para el registro)
    bool set(float hz) {
        if (hz == asked_) return false;
        asked_ = hz;
        result = XR_ERROR_FEATURE_UNSUPPORTED;
        since_ = -1;
        askLevel(hz > 80);
        bool can = false;
        for (float o : offered) can |= std::fabs(o - hz) < 0.5f;
        if (can && request_) result = request_(session_, hz);
        return true;
    }
    // load: qué parte de su tiempo gasta la gráfica (RenderScale::load; 0, no se sabe). true: ha cambiado de nivel
    bool follow(double now, float load) {
        if (asked_ <= 0 || asked_ > 80 || !level_) return false;
        const bool wants = high ? load < kEasy : load > kTight;  // quiere cambiar
        if (!(load > 0) || !wants) since_ = -1;
        else if (since_ < 0 || now < since_) since_ = now;
        else if (now - since_ >= (high ? kEasyFor : kTightFor)) {
            since_ = -1;
            askLevel(!high);
            return true;
        }
        return false;
    }
    static constexpr float kTight = 0.87f, kEasy = 0.65f;     // separados: al subir el reloj, la misma imagen gasta un 9 % menos
    static constexpr double kTightFor = 1.0, kEasyFor = 15.0;  // segundos seguidos
    void forget() { asked_ = 0; }  // al empezar otra vez la sesión: que se vuelva a pedir todo
    bool high = false;             // el nivel de la GPU que se ha pedido
    std::vector<float> offered;
    XrResult result = XR_SUCCESS, gpu = XR_SUCCESS;

private:
    void askLevel(bool up) {
        high = up;
        gpu = level_ ? level_(session_, XR_PERF_SETTINGS_DOMAIN_GPU_EXT, up ? XR_PERF_SETTINGS_LEVEL_SUSTAINED_HIGH_EXT : XR_PERF_SETTINGS_LEVEL_SUSTAINED_LOW_EXT)
                     : XR_ERROR_FEATURE_UNSUPPORTED;
    }
    double since_ = -1;  // desde cuándo quiere cambiar de nivel
    XrSession session_ = XR_NULL_HANDLE;
    PFN_xrRequestDisplayRefreshRateFB request_ = nullptr;
    PFN_xrGetDisplayRefreshRateFB now_ = nullptr;
    PFN_xrPerfSettingsSetPerformanceLevelEXT level_ = nullptr;
    float asked_ = 0;
};
