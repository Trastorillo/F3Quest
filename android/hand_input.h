// Jugar sin mandos: al soltarlos y pasar las gafas a seguir las manos, los botones, los sticks y el sitio de cada mano salen
// de lo que hacen los dedos (world/free_hands.h). El resto del juego lee sus acciones por aquí y no nota la diferencia; con
// los mandos en la mano, todo pasa tal cual.
#pragma once
#include <openxr/openxr.h>

#include <functional>
#include <utility>
#include <vector>

#include "world/free_hands.h"

struct HandInputFrame {
    XrSpace space = XR_NULL_HANDLE;
    XrTime time = 0;
    float dt = 0;
    float head[3] = {0, 0, 0}, headYaw = 0, look[3] = {0, 0, -1};
    bool menu = false, pointer = false, pip = false, pipWrist = false, vats = false, map = false, still = false, armed = false, busy[2] = {false, false};
    bool near = false, seated = false, support = false;  // la derecha tiene algo que coger al lado; en una silla; la izquierda sujeta el arma
    float squat = 0;
    bool mayFly = false, flying = false, craft = false;
    f3::HandRest rest;    // la postura de descanso, de los ajustes
    bool focused = true;  // el juego es lo que tiene delante (no el menú de las gafas)
};

class HandInput {
public:
    static HandInput& get();

    // Antes de xrCreateInstance: las extensiones que hay que pedir, de las que tengan las gafas
    void wanted(const std::function<bool(const char*)>& has, std::vector<const char*>& exts);
    // Con la sesión creada
    void init(XrInstance instance, XrSystemId system, XrSession session);
    // Decirle al sistema que el juego también se juega con las manos, en su conjunto de acciones y antes de adjuntarlo
    void createActions(XrInstance instance, XrActionSet set);
    // Justo después de xrSyncActions. Devuelve true si se acaba de pasar de los mandos a las manos o al revés
    bool update(XrSession session, const HandInputFrame& f);
    void quit();

    bool on() const { return on_; }
    bool valid(int h) const { return on_ && have_[h]; }
    const f3::HandShape& shape(int h) const { return shape_[h]; }
    bool shut(int h) const { return on_ && have_[h] && out_.grab[h]; }
    bool running() const { return on_ && out_.run; }
    const f3::HandGesturesOutput& out() const { return out_; }
    // Medir la postura de descanso (Settings > Hands). Mientras, las manos no aprietan nada
    void calibrate() { calibration_.start(); if (!on_) calibration_.fail(); }
    void cancelCalibration() { calibration_.cancel(); }
    bool calibrating() const { return calibration_.busy(); }
    int calibrationStep() const { return calibration_.step(); }
    bool takeRest(f3::HandRest& r) { if (measured_) r = rest_; return std::exchange(measured_, false); }
    // Hacia dónde señala la derecha (en el espacio de HandInputFrame): el rayo del sistema o, sin él, del hombro al nudillo
    bool ray(float from[3], float dir[3]) const;
    // Su yema y hacia dónde va el índice, para tocar de cerca
    bool finger(float tip[3], float dir[3]) const;

    // Qué acción es cada cosa. hand: 0 izquierda, 1 derecha
    struct Actions {
        XrAction move = XR_NULL_HANDLE, turn = XR_NULL_HANDLE, use = XR_NULL_HANDLE, jump = XR_NULL_HANDLE, fire = XR_NULL_HANDLE,
                 crouch = XR_NULL_HANDLE, vats = XR_NULL_HANDLE, grab = XR_NULL_HANDLE, squeeze = XR_NULL_HANDLE, nav = XR_NULL_HANDLE,
                 pan = XR_NULL_HANDLE, accept = XR_NULL_HANDLE, back = XR_NULL_HANDLE, tab = XR_NULL_HANDLE, more = XR_NULL_HANDLE,
                 pause = XR_NULL_HANDLE, prev = XR_NULL_HANDLE, next = XR_NULL_HANDLE;
        XrPath left = XR_NULL_PATH;
        XrSpace grip[2] = {XR_NULL_HANDLE, XR_NULL_HANDLE}, pipHand = XR_NULL_HANDLE, aim = XR_NULL_HANDLE;
        XrAction gripPose = XR_NULL_HANDLE;
        XrPath hands[2] = {XR_NULL_PATH, XR_NULL_PATH};
    } actions;

    XrResult boolean(XrSession s, const XrActionStateGetInfo* gi, XrActionStateBoolean* st) const;
    XrResult number(XrSession s, const XrActionStateGetInfo* gi, XrActionStateFloat* st) const;
    XrResult stick(XrSession s, const XrActionStateGetInfo* gi, XrActionStateVector2f* st) const;
    XrResult locate(XrSpace space, XrSpace base, XrTime time, XrSpaceLocation* loc) const;

private:
    bool ext_ = false, extAim_ = false, extSource_ = false, extThumb_ = false;
    XrInstance instance_ = XR_NULL_HANDLE;
    XrHandTrackerEXT tracker_[2] = {XR_NULL_HANDLE, XR_NULL_HANDLE};
    PFN_xrLocateHandJointsEXT locateJoints_ = nullptr;
    PFN_xrDestroyHandTrackerEXT destroy_ = nullptr;
    bool menuWas_ = false;
    XrPath touch_ = XR_NULL_PATH;
    bool on_ = false, have_[2] = {false, false};
    float held_[2] = {1e9f, 1e9f};  // cuánto hace que se vio cada mano: un parpadeo no la quita
    f3::HandShape shape_[2];
    f3::HandGestures gestures_;
    f3::HandGesturesOutput out_;
    f3::HandCalibration calibration_;
    f3::HandRest rest_;
    bool measured_ = false;
    bool menu_ = false;
    f3::TrackedHand right_;
    float from_[3] = {0, 0, 0}, dir_[3] = {0, 0, -1}, head_[3] = {0, 0, 0}, yaw_ = 0;
    bool ray_ = false;
    float logTime_ = 0;
};
