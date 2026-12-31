#include "hand_input.h"

#include <cmath>
#include <cstring>
#include <string>

#include "log.h"

#define LOGI(...) F3LOG(ANDROID_LOG_INFO, __VA_ARGS__)
#define LOGE(...) F3LOG(ANDROID_LOG_ERROR, __VA_ARGS__)

HandInput& HandInput::get() {
    static HandInput h;
    return h;
}

void HandInput::wanted(const std::function<bool(const char*)>& has, std::vector<const char*>& exts) {
    if (!(ext_ = has(XR_EXT_HAND_TRACKING_EXTENSION_NAME))) return;
    exts.push_back(XR_EXT_HAND_TRACKING_EXTENSION_NAME);
    if ((extAim_ = has(XR_FB_HAND_TRACKING_AIM_EXTENSION_NAME))) exts.push_back(XR_FB_HAND_TRACKING_AIM_EXTENSION_NAME);
    if ((extSource_ = has(XR_EXT_HAND_TRACKING_DATA_SOURCE_EXTENSION_NAME))) exts.push_back(XR_EXT_HAND_TRACKING_DATA_SOURCE_EXTENSION_NAME);
    if ((extThumb_ = has(XR_EXT_HAND_INTERACTION_EXTENSION_NAME) && has(XR_META_HAND_TRACKING_MICROGESTURES_EXTENSION_NAME))) {
        exts.push_back(XR_EXT_HAND_INTERACTION_EXTENSION_NAME);
        exts.push_back(XR_META_HAND_TRACKING_MICROGESTURES_EXTENSION_NAME);
    }
}

void HandInput::init(XrInstance instance, XrSystemId system, XrSession session) {
    instance_ = instance;
    xrStringToPath(instance, "/interaction_profiles/oculus/touch_controller", &touch_);
    if (!ext_) {
        LOGI("manos: estas gafas no siguen las manos");
        return;
    }
    XrSystemHandTrackingPropertiesEXT hp{XR_TYPE_SYSTEM_HAND_TRACKING_PROPERTIES_EXT};
    XrSystemProperties sp{XR_TYPE_SYSTEM_PROPERTIES};
    sp.next = &hp;
    PFN_xrCreateHandTrackerEXT create = nullptr;
    xrGetInstanceProcAddr(instance, "xrCreateHandTrackerEXT", reinterpret_cast<PFN_xrVoidFunction*>(&create));
    xrGetInstanceProcAddr(instance, "xrDestroyHandTrackerEXT", reinterpret_cast<PFN_xrVoidFunction*>(&destroy_));
    xrGetInstanceProcAddr(instance, "xrLocateHandJointsEXT", reinterpret_cast<PFN_xrVoidFunction*>(&locateJoints_));
    if (XR_FAILED(xrGetSystemProperties(instance, system, &sp)) || !hp.supportsHandTracking || !create || !locateJoints_) {
        LOGI("manos: el sistema no las sigue ahora");
        locateJoints_ = nullptr;
        return;
    }
    for (int h = 0; h < 2; ++h) {
        XrHandTrackerCreateInfoEXT ci{XR_TYPE_HAND_TRACKER_CREATE_INFO_EXT};
        ci.hand = h ? XR_HAND_RIGHT_EXT : XR_HAND_LEFT_EXT;
        ci.handJointSet = XR_HAND_JOINT_SET_DEFAULT_EXT;
        // Solo las que ven las cámaras: las que el sistema deduce de cómo se coge el mando no son para esto
        XrHandTrackingDataSourceEXT from = XR_HAND_TRACKING_DATA_SOURCE_UNOBSTRUCTED_EXT;
        XrHandTrackingDataSourceInfoEXT si{XR_TYPE_HAND_TRACKING_DATA_SOURCE_INFO_EXT};
        si.requestedDataSourceCount = 1;
        si.requestedDataSources = &from;
        if (extSource_) ci.next = &si;
        if (const XrResult r = create(session, &ci, &tracker_[h]); XR_FAILED(r)) {
            LOGE("manos: no se puede seguir la %s (%d)", h ? "derecha" : "izquierda", int(r));
            tracker_[h] = XR_NULL_HANDLE;
        }
    }
    LOGI("manos: listas (gestos del sistema %s, origen %s, pulgar %s)", extAim_ ? "sí" : "no", extSource_ ? "sí" : "no", extThumb_ ? "sí" : "no");
}

void HandInput::createActions(XrInstance instance, XrActionSet set) {
    if (!extThumb_) return;
    std::vector<XrActionSuggestedBinding> b;
    for (int h = 0; h < 2; ++h) {
        XrActionCreateInfo ac{XR_TYPE_ACTION_CREATE_INFO};
        ac.actionType = XR_ACTION_TYPE_BOOLEAN_INPUT;
        std::strcpy(ac.actionName, h ? "pulgar_der_toque" : "pulgar_izq_toque");
        std::strcpy(ac.localizedActionName, h ? "Right thumb: Thumb tap" : "Left thumb: Thumb tap");
        XrAction tap;
        if (XR_FAILED(xrCreateAction(set, &ac, &tap))) continue;
        XrPath p;
        xrStringToPath(instance, h ? "/user/hand/right/input/tap_thumb_meta/click" : "/user/hand/left/input/tap_thumb_meta/click", &p);
        b.push_back({tap, p});
    }
    XrInteractionProfileSuggestedBinding sb{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
    xrStringToPath(instance, "/interaction_profiles/ext/hand_interaction_ext", &sb.interactionProfile);
    sb.suggestedBindings = b.data();
    sb.countSuggestedBindings = uint32_t(b.size());
    if (const XrResult r = xrSuggestInteractionProfileBindings(instance, &sb); XR_FAILED(r)) {
        LOGE("manos: el sistema no acepta jugar con las manos (%d)", int(r));
        extThumb_ = false;
    }
}

bool HandInput::update(XrSession session, const HandInputFrame& f) {
    if (!locateJoints_) return false;
    f3::HandGesturesInput in;
    ray_ = false;
    bool seen = false, menuPressed = false;
    for (int h = 0; h < 2; ++h) {
        held_[h] += f.dt;
        if (tracker_[h] == XR_NULL_HANDLE) continue;
        XrHandJointLocationEXT joint[XR_HAND_JOINT_COUNT_EXT];
        XrHandJointLocationsEXT locs{XR_TYPE_HAND_JOINT_LOCATIONS_EXT};
        locs.jointCount = XR_HAND_JOINT_COUNT_EXT;
        locs.jointLocations = joint;
        XrHandTrackingAimStateFB aim{XR_TYPE_HAND_TRACKING_AIM_STATE_FB};
        XrHandTrackingDataSourceStateEXT from{XR_TYPE_HAND_TRACKING_DATA_SOURCE_STATE_EXT};
        if (extAim_) aim.next = locs.next, locs.next = &aim;
        if (extSource_) from.next = locs.next, locs.next = &from;
        XrHandJointsLocateInfoEXT li{XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT};
        li.baseSpace = f.space;
        li.time = f.time;
        if (XR_FAILED(locateJoints_(tracker_[h], &li, &locs)) || !locs.isActive) continue;
        if (extSource_ && (!from.isActive || from.dataSource == XR_HAND_TRACKING_DATA_SOURCE_CONTROLLER_EXT)) continue;
        if (!extSource_) {  // sin saber de dónde salen: con el mando en esa mano, son de él
            XrInteractionProfileState ps{XR_TYPE_INTERACTION_PROFILE_STATE};
            if (XR_SUCCEEDED(xrGetCurrentInteractionProfile(session, actions.hands[h], &ps)) && ps.interactionProfile == touch_) continue;
        }
        f3::TrackedHand& t = in.hand[h];
        t.valid = true;
        constexpr XrSpaceLocationFlags need = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
        for (int j = 0; j < f3::kHandJoints; ++j) {
            t.valid = t.valid && (joint[j].locationFlags & need) == need;
            const XrPosef& p = joint[j].pose;
            const XrQuaternionf& q = p.orientation;
            t.pos[j][0] = p.position.x, t.pos[j][1] = p.position.y, t.pos[j][2] = p.position.z;
            t.side[j][0] = 1 - 2 * (q.y * q.y + q.z * q.z), t.side[j][1] = 2 * (q.x * q.y + q.w * q.z), t.side[j][2] = 2 * (q.x * q.z - q.w * q.y);
            t.radius[j] = joint[j].radius;
        }
        seen = true;
        if (!extAim_) continue;
        if (h == 1 && (aim.status & XR_HAND_TRACKING_AIM_VALID_BIT_FB) && !(aim.status & XR_HAND_TRACKING_AIM_SYSTEM_GESTURE_BIT_FB)) {
            const XrQuaternionf& q = aim.aimPose.orientation;
            from_[0] = aim.aimPose.position.x, from_[1] = aim.aimPose.position.y, from_[2] = aim.aimPose.position.z;
            dir_[0] = -2 * (q.x * q.z + q.w * q.y), dir_[1] = -2 * (q.y * q.z - q.w * q.x), dir_[2] = -(1 - 2 * (q.x * q.x + q.y * q.y));
            ray_ = true;
        }
        in.systemGesture[h] = (aim.status & XR_HAND_TRACKING_AIM_SYSTEM_GESTURE_BIT_FB) != 0;
        if (h == 0) menuPressed = (aim.status & XR_HAND_TRACKING_AIM_MENU_PRESSED_BIT_FB) != 0;
    }
    // Las manos entran en cuanto se ven; se van al coger un mando, no por dejar de verlas (bajar los brazos)
    const bool was = on_;
    if (seen) on_ = true;
    else if (on_)
        for (const XrPath hand : actions.hands) {
            XrActionStateGetInfo gi{XR_TYPE_ACTION_STATE_GET_INFO};
            gi.action = actions.gripPose, gi.subactionPath = hand;
            XrActionStatePose st{XR_TYPE_ACTION_STATE_POSE};
            if (XR_SUCCEEDED(xrGetActionStatePose(session, &gi, &st)) && st.isActive) on_ = false;
        }
    if (on_ != was) {
        LOGI("manos: %s", on_ ? "sin mandos" : "con los mandos");
        gestures_.reset();
        out_ = {};
        have_[0] = have_[1] = false;
        held_[0] = held_[1] = 1e9f;
    }
    calibration_.tick(f.dt);
    if (!on_ && calibration_.busy()) calibration_.fail();
    if (!on_) return on_ != was;

    in.dt = f.dt;
    std::memcpy(in.head, f.head, sizeof in.head);
    std::memcpy(in.look, f.look, sizeof in.look);
    in.headYaw = f.headYaw;
    right_ = in.hand[1], std::memcpy(head_, f.head, sizeof head_), yaw_ = f.headYaw;
    in.menu = menu_ = f.menu, in.pointer = f.pointer, in.pip = f.pip, in.pipWrist = f.pipWrist, in.vats = f.vats, in.map = f.map, in.still = f.still, in.armed = f.armed;
    in.squat = f.squat, in.near = f.near, in.seated = f.seated, in.support = f.support;
    in.mayFly = f.mayFly, in.flying = f.flying, in.craft = f.craft, in.rest = f.rest;
    in.busy[0] = f.busy[0], in.busy[1] = f.busy[1];
    in.menuPressed = menuPressed && !menuWas_;
    menuWas_ = menuPressed;
    for (int h = 0; h < 2; ++h) {
        if (f3::HandShape s; handShape(in.hand[h], s)) shape_[h] = s, held_[h] = 0;
        have_[h] = held_[h] < f3::HandGestures::kLost;
    }
    const f3::HandGesturesOutput was_ = out_;
    if (calibration_.update(in, rest_)) {
        measured_ = true;
        LOGI("manos: postura de descanso medida: puño %.0f° adelante y %.0f° a la derecha, palma %.0f°", rest_.ahead * 57.29578f, rest_.right * 57.29578f, rest_.palm * 57.29578f);
    }
    if (f.focused && !calibration_.busy()) out_ = gestures_.update(in);
    else gestures_.reset(), out_ = {};
    if (out_.squat < 0 && was_.squat >= 0) LOGI("manos: agachado al %.0f %%", f.squat * 100);
    if (out_.jump && !was_.jump) LOGI("manos: salta");
    if (out_.takeOff || out_.land) LOGI("manos: %s con las dos palmas", out_.takeOff ? "despega" : "aterriza");
    if ((logTime_ += f.dt) > 30) {
        logTime_ = 0;
        auto& s = gestures_.stats;
        const auto deg = [](float r) { return r * 57.29578f; };
        LOGI("manos: puño %d veces, grados: adelante %.0f, atrás %.0f, izquierda %.0f, derecha %.0f; palma derecha %.1f s, a los lados %.0f y %.0f, hasta el %.0f %% agachado y %d saltos; toques %d y %d",
             s.fists, deg(s.tilt[0]), deg(s.tilt[1]), deg(s.tilt[2]), deg(s.tilt[3]), s.palm, deg(s.roll[0]), deg(s.roll[1]), s.squat * 100, s.jumps, s.taps[0], s.taps[1]);
        s = {};
    }
    return on_ != was;
}

bool HandInput::ray(float from[3], float dir[3]) const {
    if (!on_ || !right_.valid) return false;
    const float* knuckle = right_.pos[f3::kIndex1];
    if (ray_) {
        std::memcpy(dir, dir_, sizeof dir_);
    } else {
        const float shoulder[3] = {head_[0] + 0.17f * std::cos(yaw_), head_[1] - 0.22f, head_[2] - 0.17f * std::sin(yaw_)};
        for (int k = 0; k < 3; ++k) dir[k] = knuckle[k] - shoulder[k];
    }
    const float l = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    if (!(l > 1e-4f)) return false;
    for (int k = 0; k < 3; ++k) dir[k] /= l, from[k] = ray_ ? from_[k] : knuckle[k];
    return true;
}

bool HandInput::finger(float tip[3], float dir[3]) const {
    if (!on_ || !right_.valid) return false;
    float l = 0;
    for (int k = 0; k < 3; ++k) tip[k] = right_.pos[f3::kIndexTip][k], dir[k] = tip[k] - right_.pos[f3::kIndex1][k], l += dir[k] * dir[k];
    if (!(l > 1e-6f)) return false;
    for (int k = 0; k < 3; ++k) dir[k] /= std::sqrt(l);
    return true;
}

void HandInput::quit() {
    for (XrHandTrackerEXT& t : tracker_) {
        if (t != XR_NULL_HANDLE && destroy_) destroy_(t);
        t = XR_NULL_HANDLE;
    }
    locateJoints_ = nullptr;
    on_ = false;
}

XrResult HandInput::boolean(XrSession s, const XrActionStateGetInfo* gi, XrActionStateBoolean* st) const {
    if (!on_) return xrGetActionStateBoolean(s, gi, st);
    const Actions& a = actions;
    const XrAction x = gi->action;
    const bool down = x == a.use || x == a.accept ? out_.use : x == a.jump ? out_.jump : x == a.back ? out_.back : x == a.fire ? out_.fire
                    : x == a.vats ? out_.vats : x == a.grab ? out_.grab[1] : x == a.more ? out_.more
                    : x == a.pause ? out_.pause : x == a.prev ? out_.prevTab : x == a.next ? out_.nextTab
                    : x == a.tab ? out_.reload && !menu_ : false;
    st->isActive = XR_TRUE;
    st->currentState = down ? XR_TRUE : XR_FALSE;
    return XR_SUCCESS;
}

XrResult HandInput::number(XrSession s, const XrActionStateGetInfo* gi, XrActionStateFloat* st) const {
    if (!on_) return xrGetActionStateFloat(s, gi, st);
    st->isActive = XR_TRUE;
    st->currentState = gi->action == actions.squeeze && out_.grab[gi->subactionPath == actions.left ? 0 : 1] ? 1.0f : 0.0f;
    return XR_SUCCESS;
}

XrResult HandInput::stick(XrSession s, const XrActionStateGetInfo* gi, XrActionStateVector2f* st) const {
    if (!on_) return xrGetActionStateVector2f(s, gi, st);
    const Actions& a = actions;
    // En un menú los pasos valen como el stick izquierdo; V.A.T.S. elige con el derecho
    const float* v = gi->action == a.move || gi->action == a.nav ? out_.move : gi->action == a.turn ? (menu_ ? out_.move : out_.turn) : out_.pan;
    st->isActive = XR_TRUE;
    st->currentState = {v[0], v[1]};
    return XR_SUCCESS;
}

XrResult HandInput::locate(XrSpace space, XrSpace base, XrTime time, XrSpaceLocation* loc) const {
    const int h = space == actions.grip[1] ? 1 : space == actions.grip[0] || space == actions.pipHand ? 0 : -1;
    if (!on_ || (h < 0 && space != actions.aim)) return xrLocateSpace(space, base, time, loc);
    loc->locationFlags = 0;
    if (h < 0 || !have_[h]) return XR_SUCCESS;
    const f3::HandShape& s = shape_[h];
    const float* r = s.rot;  // filas
    XrQuaternionf q;
    const float tr = r[0] + r[4] + r[8];
    if (tr > 0) {
        const float k = std::sqrt(tr + 1) * 2;
        q = {(r[7] - r[5]) / k, (r[2] - r[6]) / k, (r[3] - r[1]) / k, k / 4};
    } else if (r[0] > r[4] && r[0] > r[8]) {
        const float k = std::sqrt(1 + r[0] - r[4] - r[8]) * 2;
        q = {k / 4, (r[1] + r[3]) / k, (r[2] + r[6]) / k, (r[7] - r[5]) / k};
    } else if (r[4] > r[8]) {
        const float k = std::sqrt(1 + r[4] - r[0] - r[8]) * 2;
        q = {(r[1] + r[3]) / k, k / 4, (r[5] + r[7]) / k, (r[2] - r[6]) / k};
    } else {
        const float k = std::sqrt(1 + r[8] - r[0] - r[4]) * 2;
        q = {(r[2] + r[6]) / k, (r[5] + r[7]) / k, k / 4, (r[3] - r[1]) / k};
    }
    loc->pose = {q, {s.pos[0], s.pos[1], s.pos[2]}};
    loc->locationFlags = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT |
                         XR_SPACE_LOCATION_POSITION_TRACKED_BIT | XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
    return XR_SUCCESS;
}
