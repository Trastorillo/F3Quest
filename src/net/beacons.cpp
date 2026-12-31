#include "net/beacons.h"

#include <algorithm>
#include <random>

namespace f3net {
namespace {
constexpr double kShout = 1, kSeek = 1, kReopen = 2, kFollower = 5;
constexpr int kMaxPerUpdate = 64;
// Al mismo amigo se le puede oír por la wifi y por internet: mientras se le oiga por la wifi, por ahí
constexpr double kNear = 3;
bool better(const Address& now, double heard, const Address& from, double t) { return !from.relayed() || now.relayed() || t - heard > kNear; }
}  // namespace

bool Beacons::reachable() const { return manual_.ip || !cfg_.broadcast || !nets().empty(); }

bool Beacons::start() {
    if (!udp_.isOpen()) {
        manual_ = {};
        if (!cfg_.address.empty() && !Address::parse(cfg_.address, manual_)) say("balizas: dirección mal escrita: " + cfg_.address);
        std::string err;
        if (!udp_.open(cfg_.port, &err)) {
            say("balizas: " + err);
            return false;
        }
        std::random_device rd;
        while (!id_) id_ = uint32_t(rd());
        say("balizas: puerto " + std::to_string(udp_.port()));
    }
    return reachable();
}

void Beacons::close() {
    lower();
    udp_.close();
    found_.clear(), events_.clear(), told_.clear();
    scanUntil_ = 0;
    id_ = 0;
}

void Beacons::forgetOnline() {
    found_.erase(std::remove_if(found_.begin(), found_.end(), [](const Found& f) { return f.at.relayed(); }), found_.end());
    followers_.erase(std::remove_if(followers_.begin(), followers_.end(), [](const Follower& f) { return f.at.relayed(); }), followers_.end());
}

void Beacons::toAll(const std::vector<uint8_t>& data) {
    for (int seat = 0; seat < 2; ++seat)
        if (udp_.friendOnline(seat)) udp_.send(Address::relay(seat), data);
    toNearby(data);
}

void Beacons::toNearby(const std::vector<uint8_t>& data) {
    if (onlineOnly_) return;  // al buscar no se tiene puesta
    if (manual_.ip) udp_.send(manual_, data);
    if (cfg_.broadcast)
        for (const Net& n : nets()) udp_.send({n.broadcast, kPort}, data);
}

std::vector<uint8_t> Beacons::mineFor(const Address& to) const {
    Beacon b = mine_;
    if (to.relayed()) b.door = online_[to == Address::relay(1)];
    return packBeacon(id_, b);
}

bool Beacons::raise(const Beacon& mine, bool onlineOnly) {
    if (!start()) return false;
    onlineOnly_ = onlineOnly;
    raised_ = true;
    mine_ = mine;
    shoutAt_ = tellAt_ = 0;
    return true;
}

void Beacons::lower() {
    if (!raised_) return;
    raised_ = false;
    const std::vector<uint8_t> bye = packBye(id_);
    for (int i = 0; i < 3; ++i) {  // alguno llegará
        for (const Follower& f : followers_) udp_.send(f.at, bye);
        toAll(bye);
    }
    followers_.clear();
    onlineOnly_ = false;
}

void Beacons::scan(double now) {
    told_.clear();
    otherVersion_ = otherData_ = false;
    if (!start()) {
        scanUntil_ = 0;
        events_.push_back({Event::kNoNetwork, "", 0});
        return;
    }
    scanUntil_ = now + kScan;
    seekAt_ = 0;
}

std::vector<Beacons::Event> Beacons::takeEvents() {
    std::vector<Event> out;
    out.swap(events_);
    return out;
}

void Beacons::take(const Packet& k, const Address& from, double now) {
    if (k.from == id_) return;  // lo propio, de vuelta
    if (k.protocol != kProtocol) {
        otherVersion_ = true;
        return;
    }
    if (k.kind == Kind::kSeek) {
        if (!raised_ || (onlineOnly_ && !from.relayed())) return;
        for (Follower& f : followers_)
            if (f.id == k.from) {
                if (better(f.at, f.heard, from, now)) f.at = from, f.heard = now;
                return;
            }
        if (followers_.size() >= kMost) return;
        followers_.push_back({k.from, from, now});
        udp_.send(from, mineFor(from));  // la primera respuesta, sin esperar
        return;
    }
    auto f = std::find_if(found_.begin(), found_.end(), [&](const Found& o) { return o.id == k.from; });
    if (k.kind == Kind::kBye) {
        if (f == found_.end()) return;
        events_.push_back({Event::kRemoved, f->beacon.name, f->id});
        found_.erase(f);
        return;
    }
    if (k.kind != Kind::kBeacon) return;
    if (f == found_.end()) {
        if (!scanning()) return;  // buscar es cosa del jugador
        if (k.beacon.data && cfg_.data && k.beacon.data != cfg_.data) {  // otros DLC: los números no dicen lo mismo
            otherData_ = true;
            return;
        }
        if (found_.size() >= kMost) return;
        found_.push_back({k.from, {}, {}, 0});
        f = found_.end() - 1;
    }
    f->beacon = k.beacon;
    if (better(f->at, f->heard, from, now) || !f->at.ip) f->at = from, f->heard = now;
    if (scanning() && std::find(told_.begin(), told_.end(), k.from) == told_.end()) {
        told_.push_back(k.from);
        events_.push_back({Event::kFound, k.beacon.name, k.from});
    }
}

void Beacons::update(double now) {
    if (!busy()) {
        if (udp_.isOpen()) udp_.close(), id_ = 0;
        return;
    }
    if (!udp_.isOpen() && now >= reopenAt_) reopenAt_ = now + kReopen, start();
    for (int i = 0; i < kMaxPerUpdate; ++i) {
        uint8_t buf[kMaxPacket + 1];
        size_t n = 0;
        Address from;
        int e = 0;
        const Udp::Got got = udp_.receive(buf, sizeof buf, n, from, &e);
        if (got == Udp::Got::kNothing) break;
        if (got == Udp::Got::kSkip) continue;
        if (got == Udp::Got::kBroken) {
            say("balizas: la red ha fallado (" + std::to_string(e) + "): se abre otra vez");
            udp_.close();
            reopenAt_ = now + kReopen;
            break;
        }
        if (const Packet k = unpack(buf, n); k.kind != Kind::kBad) take(k, from, now);
    }
    if (raised_) {
        followers_.erase(std::remove_if(followers_.begin(), followers_.end(), [&](const Follower& f) { return now - f.heard > kFollower; }), followers_.end());
        if (now >= shoutAt_) {
            shoutAt_ = now + kShout;
            for (int seat = 0; seat < 2; ++seat)
                if (udp_.friendOnline(seat)) udp_.send(Address::relay(seat), mineFor(Address::relay(seat)));
            toNearby(packBeacon(id_, mine_));
        }
        if (now >= tellAt_) {
            tellAt_ = now + kEvery;
            for (const Follower& f : followers_) udp_.send(f.at, mineFor(f.at));
        }
    }
    if (now >= seekAt_ && (scanning() || !found_.empty())) {
        seekAt_ = now + kSeek;
        const std::vector<uint8_t> data = packSeek(id_);
        for (const Found& f : found_) udp_.send(f.at, data);
        if (scanning()) toAll(data);
    }
    for (size_t i = found_.size(); i-- > 0;)
        if (now - found_[i].heard > kLost) {
            events_.push_back({Event::kLost, found_[i].beacon.name, found_[i].id});
            found_.erase(found_.begin() + long(i));
        }
    if (scanning() && now >= scanUntil_) {
        scanUntil_ = 0;
        if (told_.empty()) events_.push_back({otherData_ ? Event::kData : otherVersion_ ? Event::kVersion : Event::kNone, "", 0});
    }
}

}  // namespace f3net
