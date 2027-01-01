#include "net/link.h"

#include "net/look.h"

#include <algorithm>
#include <random>
#include <vector>

namespace f3net {
namespace {

constexpr double kHelloEvery = 1, kAnswerEvery = 0.2, kReopenEvery = 2, kRefusedShown = 5, kRefuseEvery = 1;
constexpr int kMaxPerUpdate = 64;  // paquetes por fotograma: una avalancha no para el juego

constexpr double kSlept = 2;           // s sin que nadie llame a update()
constexpr size_t kMailWindow = 16;  // recados en camino a la vez

uint32_t atRandom() {
    std::random_device rd;
    uint32_t n;
    do n = uint32_t(rd()); while (!n);
    return n;
}
uint32_t clockMs(double now) { return uint32_t(uint64_t(now * 1000)); }

}  // namespace

bool Link::open(const Config& c, std::string* error) {
    close();
    cfg_ = c;
    manual_ = {};
    if (!c.address.empty() && !Address::parse(c.address, manual_)) {
        if (error) *error = "dirección mal escrita: " + c.address;
        return false;
    }
    id_ = atRandom();
    wanted_ = true;
    helloAt_ = answerAt_ = poseAt_ = fingersAt_ = reopenAt_ = refuseAt_ = 0, refusedAt_ = -100;
    seq_ = 0, stats_ = {};
    now_ = -1;
    asking_ = false;
    mailIn_.clear(), unheard_.clear(), lookIn_.clear();
    if (!udp_.open(cfg_.port, error)) return false;
    state_ = State::kSearching;
    return true;
}

void Link::close() {
    if (peer_ && udp_.isOpen()) receive(now_);  // puede que ya esté aquí la respuesta a lo último que se dijo
    if (peer_)
        for (int i = 0; i < 3; ++i) send(peerAt_, packBye(id_));  // alguno llegará
    if (peer_ && peerAt_.relayed()) udp_.send(peerAt_, packBye(id_), true);  // la conexión directa puede estar aún a medias
    drop();
    udp_.close();
    wanted_ = false;
    state_ = State::kOff;
}

void Link::drop() {
    peer_ = 0;
    peerAt_ = {};
    track_.clear();
    latest_ = {}, actorsSeen_ = actorsSent_ = 0;
    fightIn_.clear();
    metaIn_.clear(), debugIn_.clear(), lookIn_.clear(), partyIn_.clear();
    voiceIn_.clear(), voiceOn_ = -1;
    for (OtherGuest& o : others_) o.track.clear(), o.id = 0, o.voice.clear();
    otherIn_.clear();
    version_.clear(), name_.clear();
    forgetWorld();
    for (auto& m : mailOut_) unheard_.push_back(std::move(m));
    mailOut_.clear();
    outBox_ = atRandom(), outSeq_ = 0, mailSent_ = 0;  // la cuenta de los que llegan sigue: es del otro (Mail::box)
    theirTime_ = 0, rtt_ = -1;
}

void Link::send(const Address& to, const std::vector<uint8_t>& data) {
    if (const size_t n = udp_.send(to, data)) ++stats_.sent, stats_.sentBytes += n;
}

Hello Link::about() const {
    Hello h;
    h.role = cfg_.role, h.data = cfg_.data, h.heard = peer_, h.version = cfg_.version, h.name = cfg_.name;
    return h;
}

// No se entra con ese: se apunta por qué y se le contesta, para que él también lo sepa
void Link::refuse(State why, const Address& to, double now) {
    if (!peer_) {
        static const char* const names[] = {"", "", "", "", "con otra versión del cooperativo", "con otros datos del juego", "con el mismo papel", "ya con otro"};
        if (now - refusedAt_ > kRefusedShown || refused_ != why) say("alguien en " + to.text(false) + " " + names[int(why)]);
        refused_ = why;
        refusedAt_ = now;
    }
    if (now < refuseAt_) return;
    refuseAt_ = now + kRefuseEvery;
    send(to, packHello(id_, about()));
}

void Link::hello(double now) {
    Hello h = about();
    // Si no se le oye ya no se está con él: que otro, o él mismo si ha vuelto a entrar, pueda unirse
    if (now - heard_ > PoseTrack::kLost) h.heard = 0;
    h.time = std::max(1u, clockMs(now));
    if (theirTime_) h.echo = theirTime_, h.held = uint16_t(std::clamp((now - theirTimeAt_) * 1000, 0.0, 65535.0));
    const std::vector<uint8_t> data = packHello(id_, h);
    if (peer_) send(peerAt_, data);
    // Sin amigo, o callado (puede haber vuelto con otra dirección): a todos
    if (!peer_ || now - heard_ > PoseTrack::kLost) {
        if (manual_.ip) send(manual_, data);
        if (cfg_.broadcast)
            for (const Net& n : nets()) send({n.broadcast, kPort}, data);
    }
}

void Link::take(const Packet& k, const Address& from, double now) {
    if (k.from == id_) return;  // el aviso propio, de vuelta
    if (k.kind == Kind::kHello) {
        if (k.from != peer_) {
            if (k.protocol != kProtocol) return refuse(State::kVersion, from, now);
            if (k.hello.role == cfg_.role) return refuse(State::kSameRole, from, now);
            if (k.hello.data && cfg_.data && k.hello.data != cfg_.data) return refuse(State::kData, from, now);
            if (peer_ && now - heard_ <= PoseTrack::kLost) return refuse(State::kBusy, from, now);  // ya se está con otro
            if (k.hello.heard && k.hello.heard != id_) return refuse(State::kBusy, from, now);      // lo está él
            drop();
            peer_ = k.from;
            say((cfg_.role == Role::kHost ? "invitado en " : "anfitrión en ") + from.text(true) + ", F3Quest " + k.hello.version);
            refusedAt_ = -100;
        } else if (k.hello.heard && k.hello.heard != id_) {
            drop();  // en un corte se ha unido a otro
            return refuse(State::kBusy, from, now);
        }
        peerAt_ = from;
        heard_ = now;
        version_ = k.hello.version, name_ = k.hello.name;
        if (k.hello.time) theirTime_ = k.hello.time, theirTimeAt_ = now;
        if (k.hello.echo) {
            const int32_t ms = int32_t(clockMs(now) - k.hello.echo - k.hello.held);
            if (ms >= 0 && ms < 5000) rtt_ = float(ms);
        }
        if (k.hello.heard != id_ && now >= answerAt_) answerAt_ = now + kAnswerEvery, hello(now);  // aún no sabe que se le oye
        return;
    }
    if (k.from != peer_ || !(from == peerAt_)) return;
    if (k.kind == Kind::kBye) {
        say("el amigo se ha ido");
        drop();
        return;
    }
    if (k.kind == Kind::kWant || k.kind == Kind::kWorld || k.kind == Kind::kPiece) return takeWorldPart(k, now);
    if (k.kind == Kind::kMail || k.kind == Kind::kMailGot) return takeMailPart(k, now);
    if (k.kind == Kind::kActors) {
        if (cfg_.role == Role::kGuest && int32_t(k.seq - actorsSeen_) > 0) {
            actorsSeen_ = k.seq;
            // Dos seguidos sin que nadie los mire: del primero solo valen los disparos
            std::vector<SeenShot> shots = std::move(latest_.shots);
            if (latest_.place != k.actors.place || shots.size() > 2 * kMaxSeen) shots.clear();
            latest_ = k.actors;
            latest_.shots.insert(latest_.shots.begin(), shots.begin(), shots.end());
        }
        return;
    }
    if (k.kind == Kind::kVoice) {
        if (voiceIn_.size() < 100) voiceIn_.insert(voiceIn_.end(), k.voice.begin(), k.voice.end());
        return;
    }
    if (k.kind == Kind::kOther) return takeOtherPacket(k.inner, k.other, now);
    if (k.kind == Kind::kHands) return track_.addFingers(k.pose.time, k.pose.fingers);
    if (k.kind == Kind::kRadio) return track_.addRadio(k.pose.radio);
    if (k.kind == Kind::kRide) return track_.addRide(k.pose.time, k.pose.ride);
    if (k.kind != Kind::kPose) return;
    heard_ = now;
    track_.add(k.seq, k.pose, now);
}

void Link::passOn(const std::vector<uint8_t>& packet, int who) {
    if (!peer_ || cfg_.role != Role::kHost) return;
    if (const auto bytes = packFromOther(id_, packet, who); !bytes.empty()) send(peerAt_, bytes);
}

void Link::takeOtherPacket(const std::vector<uint8_t>& inner, int who, double now) {
    if (cfg_.role != Role::kGuest) return;
    const Packet k = unpack(inner.data(), inner.size());
    if (k.protocol != kProtocol || (k.kind != Kind::kPose && k.kind != Kind::kHands && k.kind != Kind::kRide && k.kind != Kind::kRadio && k.kind != Kind::kVoice)) return;
    OtherGuest& o = others_[who];
    if (k.from != o.id) o.id = k.from, o.track.clear(), o.voice.clear();
    if (k.kind == Kind::kPose) o.track.add(k.seq, k.pose, now);
    else if (k.kind == Kind::kHands) o.track.addFingers(k.pose.time, k.pose.fingers);
    else if (k.kind == Kind::kRadio) o.track.addRadio(k.pose.radio);
    else if (k.kind == Kind::kRide) o.track.addRide(k.pose.time, k.pose.ride);
    else if (o.voice.size() < 100) o.voice.insert(o.voice.end(), k.voice.begin(), k.voice.end());
}

// ------------------------------------------------------------------ el mundo del anfitrión

void Link::forgetWorld() {
    asked_ = waiting_ = false;
    worldOut_.clear(), worldIn_.clear(), pieces_.clear(), batchOf_.clear();
    outId_ = inId_ = 0;
    missing_ = 0;
    wantAt_ = 0;
}

void Link::giveWorld(std::vector<uint8_t> bytes) {
    if (!worldAsked() || bytes.empty() || bytes.size() > kMaxWorld) return;
    worldOut_ = std::move(bytes);
    outId_ = atRandom();
    say("se da el mundo: " + std::to_string(worldOut_.size()) + " bytes");
    send(peerAt_, packWorld(id_, outId_, uint32_t(worldOut_.size())));
}

bool Link::takeWorld(std::vector<uint8_t>& out) {
    if (!asking_ || pieces_.empty() || missing_) return false;
    out = std::move(worldIn_);
    asking_ = false;
    forgetWorld();
    return true;
}

void Link::takeWorldPart(const Packet& k, double now) {
    heard_ = now;
    const WorldPart& p = k.world;
    if (cfg_.role == Role::kHost) {
        if (k.kind != Kind::kWant) return;
        asked_ = true;
        if (worldOut_.empty() || p.id != outId_) return send(peerAt_, packWorld(id_, outId_, uint32_t(worldOut_.size())));
        for (uint16_t i : p.want)
            if (const size_t at = size_t(i) * kPiece; at < worldOut_.size())
                send(peerAt_, packPiece(id_, outId_, i, worldOut_.data() + at, std::min(kPiece, worldOut_.size() - at)));
        return;
    }
    if (!asking_) return;
    if (k.kind == Kind::kWorld) {
        waiting_ = !p.id;
        if (!p.id || p.id == inId_) return;
        inId_ = p.id;
        worldIn_.assign(p.size, 0);
        pieces_.assign((p.size + kPiece - 1) / kPiece, false);
        missing_ = pieces_.size();
        batchOf_.clear();
        wantAt_ = 0;
        return;
    }
    if (k.kind != Kind::kPiece || !inId_ || p.id != inId_ || p.index >= pieces_.size() || pieces_[p.index]) return;
    const size_t at = size_t(p.index) * kPiece;
    if (p.bytes.size() != std::min(kPiece, worldIn_.size() - at)) return;
    std::copy(p.bytes.begin(), p.bytes.end(), worldIn_.begin() + long(at));
    pieces_[p.index] = true;
    --missing_;
}

// En cada vuelta: si ha llegado todo lo último que se pidió, lo siguiente; si no, al rato, otra vez lo que falte
void Link::wantWorld(double now) {
    if (!asking_ || !peer_ || (inId_ && !missing_)) return;
    const bool done = inId_ && std::all_of(batchOf_.begin(), batchOf_.end(), [&](uint16_t i) { return pieces_[i]; });
    if (now < wantAt_ && !(done && !batchOf_.empty())) return;
    batchOf_.clear();
    for (size_t i = 0; i < pieces_.size() && batchOf_.size() < kMaxWant; ++i)
        if (!pieces_[i]) batchOf_.push_back(uint16_t(i));
    wantAt_ = now + (inId_ ? std::clamp(rtt_ * 0.002, 0.06, 1.2) : 0.25);
    send(peerAt_, packWant(id_, inId_, batchOf_));
}

// ------------------------------------------------------------------ recados

void Link::sendActors(const Actors& actors) {
    if (!peer_ || cfg_.role != Role::kHost) return;
    const auto bytes = packActors(id_, ++actorsSent_, actors);
    if (!bytes.empty()) send(peerAt_, bytes);
}

void Link::sendVoice(const std::vector<VoiceFrame>& frames) {
    if (!peer_) return;
    const auto bytes = packVoice(id_, frames);
    if (!bytes.empty()) send(peerAt_, bytes);
}

void Link::post(std::vector<uint8_t> bytes) {
    if (peer_ && !bytes.empty() && bytes.size() <= kPiece) mailOut_.push_back(std::move(bytes));
}

void Link::takeMailPart(const Packet& k, double now) {
    heard_ = now;
    if (k.kind == Kind::kMailGot) {
        if (k.mail.box != outBox_ || k.mail.seq <= outSeq_ || k.mail.seq - outSeq_ > mailSent_) return;
        const size_t n = k.mail.seq - outSeq_;
        mailOut_.erase(mailOut_.begin(), mailOut_.begin() + long(n));
        outSeq_ += uint32_t(n), mailSent_ -= n;
        return;
    }
    if (k.mail.box != inBox_) inBox_ = k.mail.box, inSeq_ = 0, early_.clear();
    if (k.mail.seq > inSeq_ && k.mail.seq - inSeq_ <= kMailWindow) early_[k.mail.seq] = k.mail.bytes;
    for (auto it = early_.begin(); it != early_.end() && it->first == inSeq_ + 1; it = early_.erase(it)) {
        ++inSeq_;
        const auto& data = it->second;
        Fight event;
        if (unpackFight(data, event)) {
            if (fightIn_.size() < 64) fightIn_.push_back(event);
        } else if (std::string meta; unpackMeta(data, meta)) {
            metaIn_ = meta;
        } else if (bool on = false; unpackVoiceOn(data, on)) {
            voiceOn_ = on;
        } else if (Look look; unpackLook(data, look)) {
            lookIn_ = data;
        } else if (Debug d; unpackDebug(data, d)) {
            if (debugIn_.size() < 64) debugIn_.push_back(std::move(d));
        } else if (Party p; unpackParty(data, p)) {
            if (partyIn_.size() < 4096) partyIn_.push_back(std::move(p));
        } else if (Other o; unpackOther(data, o)) {
            if (otherIn_.size() < 64 && cfg_.role == Role::kGuest) otherIn_.push_back(std::move(o));
        } else mailIn_.push_back(std::move(it->second));
    }
    send(peerAt_, packMailGot(id_, inBox_, inSeq_));
}

// Los nuevos salen al momento; si tarda la respuesta, otra vez todos los que faltan
void Link::sendMail(double now) {
    if (!peer_ || mailOut_.empty()) return;
    if (mailSent_ && now >= mailAt_) mailSent_ = 0;
    const size_t to = std::min(mailOut_.size(), kMailWindow);
    if (mailSent_ >= to) return;
    for (; mailSent_ < to; ++mailSent_) send(peerAt_, packMail(id_, outBox_, outSeq_ + 1 + uint32_t(mailSent_), mailOut_[mailSent_]));
    mailAt_ = now + std::clamp(rtt_ * 0.003, 0.1, 1.2);
}

void Link::receive(double now) {
    for (int i = 0; i < kMaxPerUpdate; ++i) {
        uint8_t buf[kMaxPacket + 1];
        size_t n = 0;
        Address from;
        int e = 0;
        const Udp::Got got = udp_.receive(buf, sizeof buf, n, from, &e);
        if (got == Udp::Got::kNothing) return;
        if (got == Udp::Got::kSkip) continue;
        if (got == Udp::Got::kBroken) {
            say("la red ha fallado (" + std::to_string(e) + "): se abre otra vez");
            udp_.close();
            reopenAt_ = now + kReopenEvery;
            return;
        }
        ++stats_.received, stats_.receivedBytes += n;
        const Packet k = unpack(buf, n);
        if (k.kind == Kind::kBad) { ++stats_.bad; continue; }
        if (heardFrom && peer_ && k.from == peer_ && from == peerAt_ && (k.kind == Kind::kPose || k.kind == Kind::kHands || k.kind == Kind::kRide || k.kind == Kind::kRadio || k.kind == Kind::kVoice))
            heardFrom(k.kind, {buf, buf + n});
        take(k, from, now);
    }
}

// La app ha estado parada (gafas dormidas): lo que se ha ido guardando es viejo, y el otro puede haber dado ya por perdido lo que
// decía. Si sigue ahí, lo repetirá
void Link::throwAway() {
    uint8_t buf[kMaxPacket + 1];
    size_t n = 0;
    Address from;
    int e = 0;
    for (int i = 0; i < 20000; ++i)
        if (const Udp::Got got = udp_.receive(buf, sizeof buf, n, from, &e); got == Udp::Got::kNothing || got == Udp::Got::kBroken) return;
}

void Link::update(double now, const Pose* mine) {
    if (!wanted_) return;
    const bool slept = now_ >= 0 && now - now_ > kSlept;
    now_ = now;
    if (!udp_.isOpen()) {
        state_ = State::kOff;
        if (now < reopenAt_) return;
        reopenAt_ = now + kReopenEvery;
        if (!udp_.open(cfg_.port, nullptr)) return;
    }
    if (slept) throwAway();
    receive(now);
    if (!udp_.isOpen()) return;
    if (now >= helloAt_) helloAt_ = now + kHelloEvery, hello(now);
    wantWorld(now);
    sendMail(now);
    if (peer_ && mine && now >= poseAt_) {
        // A ritmo fijo, sin acumular retraso si hubo un parón
        poseAt_ += 1 / double(kPoseHz);
        if (poseAt_ <= now) poseAt_ = now + 1 / double(kPoseHz);
        Pose p = *mine;
        p.time = clockMs(now);
        send(peerAt_, packPose(id_, ++seq_, p));
        if (const auto ride = packRide(id_, p); !ride.empty()) send(peerAt_, ride);
        if (now >= radioAt_) {
            radioAt_ = now + kRadioEvery;
            if (const auto radio = packRadio(id_, p); !radio.empty()) send(peerAt_, radio);
        }
        if (now >= fingersAt_) {  // los dedos, en una de cada dos
            fingersAt_ = now + 0.75 / double(kFingersHz);
            if (const auto hands = packHands(id_, p); !hands.empty()) send(peerAt_, hands);
        }
    }
    if (!peer_) state_ = now - refusedAt_ < kRefusedShown ? refused_ : State::kSearching;
    else if (now - heard_ > PoseTrack::kLost) state_ = State::kSilent;
    else state_ = track_.silence(now) <= PoseTrack::kLost ? State::kLinked : state_ == State::kLinked ? State::kSilent : State::kSearching;
}

std::string Link::myAddress() const {
    const std::vector<Net> all = nets();
    return all.empty() ? "" : Address{all[0].ip, udp_.port()}.text(udp_.port() != kPort && udp_.port());
}

std::string Link::friendAddress() const { return peer_ ? peerAt_.text(false) : ""; }

Link::Stats Link::stats() const {
    Stats s = stats_;
    s.poses = track_.received(), s.missed = track_.missed();
    return s;
}

}  // namespace f3net
