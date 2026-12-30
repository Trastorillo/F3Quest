#include "hand_hints_vr.h"

#include <cstring>

#include "log.h"

bool HandHintsVr::update(const f3::HandHintsInput& in, const f3::GameData* data, const float elbow[2][3], const float wrist[2][3], const float eye[3],
                         const float rgb[3], float opacity) {
    const f3::HandHint before[2] = {logic.hint(0), logic.hint(1)};
    const int known = logic.known;
    const bool changed = logic.update(in);
    for (int i = 0; i < int(f3::HandHint::kCount); ++i)
        if ((logic.known & ~known) >> i & 1) F3LOG_ONLY("manos: aprendido %s", f3::handHint(f3::HandHint(i)).name);
    for (int h = 0; h < 2; ++h) {
        Side& s = side_[h];
        s.on = false;
        const f3::HandHint now = logic.hint(h);
        if (now == f3::HandHint::kCount || logic.alpha(h) <= 0 || !in.valid[h] || !data) {
            s.place.reset();
            continue;
        }
        if (now != before[h]) F3LOG_ONLY("manos: pista %s", f3::handHint(now).name);
        if (!tried_) {
            tried_ = true;
            label_ = std::make_unique<f3::HandHintLabel>(*data);
            ready_ = label_->ready();
            if (ready_) {
                canvas_.resize(f3::HandHintLabel::kW, f3::HandHintLabel::kH);
                for (Side& o : side_) o.panel.init(f3::HandHintLabel::kW, f3::HandHintLabel::kH);
            }
        }
        if (!ready_) continue;
        if (s.drawn != now || std::memcmp(s.rgb, rgb, sizeof s.rgb) != 0) {
            s.drawn = now;
            std::memcpy(s.rgb, rgb, sizeof s.rgb);
            label_->render(now, rgb, canvas_.px);
            s.panel.upload(canvas_);
        }
        // Encima de la izquierda va la salud; con el arma en la derecha, debajo, que arriba está la mira
        const float lift = h == 0 ? 0.13f : in.armed ? -0.13f : 0.10f;
        s.on = s.place.place(elbow[h], wrist[h], eye, lift, in.dt, s.model);
        s.panel.alpha = logic.alpha(h) * opacity;
    }
    return changed;
}

void HandHintsVr::draw(const float viewProj[16]) const {
    for (const Side& s : side_) {
        if (!s.on) continue;
        float mvp[16];
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 4; ++r) {
                float v = 0;
                for (int k = 0; k < 4; ++k) v += viewProj[k * 4 + r] * s.model[c * 4 + k];
                mvp[c * 4 + r] = v;
            }
        s.panel.draw(mvp);
    }
}
