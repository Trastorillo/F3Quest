#include "remote_player.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "log.h"
#include "world/friend_body.h"

namespace {

constexpr int kW = 624, kH = 128, kCols = 50, kLine = 20;
constexpr float kWidth = 0.95f, kDist = 1.4f, kDown = 0.38f;  // metros
const uint8_t kPaper[4] = {0, 0, 0, 170}, kInk[4] = {60, 255, 120, 255};

float apart(const float a[3], const float b[3]) { return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]); }

}  // namespace

void RemotePlayer::open(const std::string& version, uint32_t data, const std::string& address) {
    close();
    on_ = true;
    address_ = address;
    failed_.clear();
    link_.log = [](const std::string& s) { F3LOG(ANDROID_LOG_INFO, "cooperativo: %s", s.c_str()); };
    f3net::Link::Config c;
    c.version = version, c.data = data, c.address = address;
    std::string err;
    if (!link_.open(c, &err)) {
        F3LOG(ANDROID_LOG_ERROR, "cooperativo: %s", err.c_str());
        failed_ = address.empty() ? "CO-OP: NO NETWORK" : "CO-OP: WRONG ADDRESS: " + address;
        return;
    }
    F3LOG(ANDROID_LOG_INFO, "cooperativo: se busca al amigo%s, puerto %u, datos %08X", address.empty() ? "" : " en la dirección escrita", link_.port(), data);
}

void RemotePlayer::close() {
    link_.close();
    on_ = shown_ = apart_ = met_ = false;
    text_.clear();
}

bool RemotePlayer::takeApart() {
    const bool a = apart_;
    apart_ = false;
    return a;
}

void RemotePlayer::update(double now, float dt, const f3net::Pose* mine, uint32_t place, const f3::PlayerBody* body,
                          const std::function<bool(float, float, float, float, float&)>& ground) {
    if (!on_) return;
    link_.update(now, mine);
    using State = f3net::Link::State;
    const State state = link_.state();
    f3net::Pose p;
    const bool here = link_.friendPose(now, p), same = here && place && p.place == place;
    if (!here && state == State::kSearching) met_ = false;
    if (here && !met_ && mine) {
        met_ = true;
        metAt_ = now;
        // Los dos empiezan en el mismo punto de la celda
        apart_ = same && link_.second() && apart(p.eye, mine->eye) < 60;
    }
    const bool was = shown_;
    shown_ = same && body && body->valid();
    if (shown_) {
        if (!was || apart(p.eye, pose_.eye) > f3net::PoseTrack::kJump) state_ = {};  // acaba de aparecer
        f3::BodyPoseInput in = f3::bodyInputOf(p);
        in.dt = dt;
        if (p.onGround) in.ground = ground;
        in.weaponDrawn = p.armed && body->hasWeapon();
        clock_ += dt;
        f3::posePlayerBody(*body, state_, in, clock_, bones_);
        f3::poseFriendHead(*body, state_, p, bones_);
        pose_ = p;
        pose_.armed = in.weaponDrawn;
    }

    if (!failed_.empty()) text_ = failed_;
    else if (state == State::kOff) text_ = "CO-OP: NO NETWORK. TURN ON THE WI-FI.";
    else if (state == State::kVersion) text_ = "CO-OP: THE OTHER HEADSET HAS A DIFFERENT VERSION OF F3QUEST.";
    else if (state == State::kData) text_ = "CO-OP: THE OTHER HEADSET HAS DIFFERENT GAME DATA. BOTH NEED THE SAME DLC.";
    else if (state == State::kSilent) text_ = here ? "CO-OP: YOUR FRIEND IS NOT RESPONDING." : "CO-OP: CONNECTION LOST. WAITING FOR YOUR FRIEND.";
    else if (state == State::kSearching && !link_.friendAddress().empty()) text_ = "CO-OP: FRIEND FOUND. WAITING FOR THEM TO LOAD.";
    else if (state == State::kSearching) {
        if (now - notedAt_ > 1 || text_.empty()) {
            const std::string me = link_.myAddress();
            text_ = me.empty() ? "CO-OP: NO NETWORK. TURN ON THE WI-FI."
                               : "CO-OP: LOOKING FOR YOUR FRIEND ON THIS WI-FI." +
                                     (address_.empty() ? std::string() : " ALSO AT " + address_ + ".") + " THIS HEADSET IS " + me;
        }
    } else if (here && !same) text_ = "CO-OP: YOUR FRIEND IS IN ANOTHER PLACE.";
    else text_ = now - metAt_ < 5 ? "CO-OP: YOUR FRIEND IS HERE." : "";

    if (now - notedAt_ > (state == State::kSearching ? 1 : 10)) {
        notedAt_ = now;
        if (state == State::kLinked) {
            const f3net::Link::Stats s = link_.stats();
            F3LOG(ANDROID_LOG_INFO, "cooperativo: %u posturas, %u perdidas, ida y vuelta %.0f ms, enviados %.1f kB, recibidos %.1f kB, malos %llu", s.poses, s.missed,
                  link_.rttMs(), double(s.sentBytes) / 1000, double(s.receivedBytes) / 1000, (unsigned long long)s.bad);
        }
    }
}

void RemotePlayer::drawText(const float eyeHead[16]) {
    if (!on_ || text_.empty()) return;
    if (!panel_.program) {
        canvas_.resize(kW, kH);
        panel_.init(kW, kH);
    }
    if (text_ != drawn_) {
        drawn_ = text_;
        std::memset(canvas_.px.data(), 0, canvas_.px.size());
        const std::vector<std::string> lines = vrtext::wrap(vrtext::plain(text_), kCols);
        const int n = std::min(int(lines.size()), (kH - 16) / kLine);
        canvas_.fill(0, 0, kW, 16 + n * kLine, kPaper);
        for (int i = 0; i < n; ++i) canvas_.text((kW - int(lines[size_t(i)].size()) * 12) / 2, 10 + i * kLine, lines[size_t(i)], kInk);
        panel_.upload(canvas_);
    }
    // Cuadro de 1 × 1 -> delante de la cabeza y un poco por debajo de la vista
    const float w = kWidth, h = kWidth * kH / kW;
    float mvp[16];
    for (int r = 0; r < 4; ++r) {
        mvp[r] = eyeHead[r] * w;
        mvp[4 + r] = eyeHead[4 + r] * h;
        mvp[8 + r] = eyeHead[8 + r];
        mvp[12 + r] = eyeHead[4 + r] * -kDown + eyeHead[8 + r] * -kDist + eyeHead[12 + r];
    }
    panel_.draw(mvp);
}
