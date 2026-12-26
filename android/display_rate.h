// La pantalla de las gafas a 72 o a 90 Hz (XR_FB_display_refresh_rate), en caliente. A 90 hay un 20 % menos de tiempo por
// imagen, así que además se pide a la GPU un nivel alto y sostenido (XR_EXT_performance_settings). A 72, uno moderado, para que
// se caliente menos: el alto es el que ponen las gafas si no se pide nada. Es solo el mínimo; con carga lo suben ellas.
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
        high = hz > 80;
        gpu = level_ ? level_(session_, XR_PERF_SETTINGS_DOMAIN_GPU_EXT, high ? XR_PERF_SETTINGS_LEVEL_SUSTAINED_HIGH_EXT : XR_PERF_SETTINGS_LEVEL_SUSTAINED_LOW_EXT)
                     : XR_ERROR_FEATURE_UNSUPPORTED;
        bool can = false;
        for (float o : offered) can |= std::fabs(o - hz) < 0.5f;
        if (can && request_) result = request_(session_, hz);
        return true;
    }
    void forget() { asked_ = 0; }  // al empezar otra vez la sesión: que se vuelva a pedir todo
    bool high = false;             // el nivel de la GPU que se ha pedido
    std::vector<float> offered;
    XrResult result = XR_SUCCESS, gpu = XR_SUCCESS;

private:
    XrSession session_ = XR_NULL_HANDLE;
    PFN_xrRequestDisplayRefreshRateFB request_ = nullptr;
    PFN_xrGetDisplayRefreshRateFB now_ = nullptr;
    PFN_xrPerfSettingsSetPerformanceLevelEXT level_ = nullptr;
    float asked_ = 0;
};
