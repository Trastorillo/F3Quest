#include "net/relay.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <random>

namespace f3net {
namespace {
constexpr double kFirstWait = 2, kLongestWait = 30;  // s entre intentos: el que abre, cada vez más espaciados
constexpr size_t kWaiting = 2000;                    // paquetes sin recoger por canal

std::string randomCode() {
    std::random_device rd;
    std::uniform_int_distribution<size_t> pick(0, std::strlen(kCodeAlphabet) - 1);
    std::string s;
    while (s.size() < kCodeLetters) s += kCodeAlphabet[pick(rd)];
    return s;
}
std::string randomKey() {
    std::random_device rd;
    std::uniform_int_distribution<int> pick(0, 15);
    std::string s;
    while (s.size() < 32) s += "0123456789abcdef"[pick(rd)];
    return s;
}
}  // namespace

std::string cleanCode(const std::string& typed) {
    std::string s;
    for (const char c : typed)
        if (c != ' ') s += char(std::toupper(uint8_t(c)));
    if (s.size() != kCodeLetters) return "";
    for (const char c : s)
        if (!std::strchr(kCodeAlphabet, c)) return "";
    return s;
}

void Relay::start(Role r, const std::string& code) {
    leave();
    events_.clear();
    role_ = r;
    wanted_ = code;
    if (key_.empty()) key_ = randomKey();
    wait_ = kFirstWait;
    connect();
}

void Relay::host() {
    if (available()) start(kHost, randomCode());
}

bool Relay::join(const std::string& typed) {
    const std::string code = cleanCode(typed);
    if (code.empty() || !available()) return false;
    start(kGuest, code);
    return true;
}

void Relay::leave() {
    if (role_ != kNone) {
        flush(0, true);
        pipe_->close();
    }
    role_ = kNone;
    in_ = other_ = been_ = trying_ = told_ = false;
    code_.clear(), wanted_.clear(), batch_.clear();
    retryAt_ = outSince_ = -1;
    for (auto& q : inbox_) q.clear();
}

void Relay::connect() {
    trying_ = true;
    retryAt_ = -1;
    pipe_->open(server_ + "/room/" + wanted_, role_ == kHost ? "host" : "guest", key_);
}

void Relay::failed(double now) {
    const int why = pipe_->why();
    if (in_) say("internet: se ha cortado (" + std::to_string(why) + ")"), wait_ = 0.5, outSince_ = now;
    in_ = other_ = trying_ = false;
    batch_.clear();
    if (role_ == kHost) {
        if (why == 409) {  // ese código ya lo tiene otro
            wanted_ = randomCode();
            code_.clear();
        } else if (!been_ && !told_) {
            told_ = true;
            events_.push_back(Event::kNoServer);
        }
    } else if (!been_ || (outSince_ >= 0 && now - outSince_ > kStay)) {
        const bool first = !been_;
        leave();
        if (first) events_.push_back(why == 404 ? Event::kNobody : why == 409 ? Event::kFull : Event::kNoServer);
        return;
    }
    retryAt_ = now + wait_;
    // De un corte se vuelve deprisa: a los 10 s se acaba la visita (FriendVisit::kLost)
    const double most = !been_ ? kLongestWait : now - outSince_ < 30 ? 2.0 : 15.0;
    wait_ = std::min(std::max(wait_ * 1.6, 1.0), most);
}

void Relay::take(const std::vector<uint8_t>& m) {
    ++stats_.in, stats_.inBytes += m.size();
    for (size_t at = 0; at + 3 <= m.size();) {
        const size_t channel = m[at], n = size_t(m[at + 1]) | size_t(m[at + 2]) << 8;
        at += 3;
        if (channel >= kChannels || !n || n > m.size() - at) return;
        auto& q = inbox_[channel];
        if (q.size() >= kWaiting) q.pop_front();
        q.emplace_back(m.begin() + long(at), m.begin() + long(at + n));
        at += n;
    }
}

void Relay::update(double now) {
    if (role_ == kNone) return;
    if (retryAt_ >= 0) {
        if (now >= retryAt_) connect();
        return;
    }
    // Antes de mirar si se ha cortado, lo que llegara a tiempo
    const Pipe::State s = pipe_->state();
    if (s == Pipe::State::kOpen && !in_) {
        in_ = true, trying_ = false, other_ = false, told_ = false;
        wait_ = kFirstWait, outSince_ = -1;
        const bool isNew = code_ != wanted_;
        code_ = wanted_;
        been_ = true;
        say("internet: dentro de la sala");  // el código, no: el registro se comparte
        if (isNew) events_.push_back(Event::kIn);
    }
    Pipe::Message m;
    while (in_ && pipe_->receive(m)) {
        if (!m.text) { take(m.bytes); continue; }
        const std::string word(m.bytes.begin(), m.bytes.end());
        if (word == "here") other_ = true;
        if (word == "gone") other_ = false;
    }
    if (s == Pipe::State::kClosed) failed(now);
}

void Relay::flush(double now, bool all) {
    if (batch_.empty() || (!all && now < flushAt_)) return;
    flushAt_ = now + kFlush;
    if (in_ && pipe_->send(batch_)) ++stats_.out, stats_.outBytes += batch_.size();
    else ++stats_.lost;
    batch_.clear();
}

size_t Relay::send(size_t channel, const std::vector<uint8_t>& data) {
    if (!friendHere() || channel >= kChannels || data.empty() || data.size() > 0xFFFF || data.size() + 3 > kBiggest) return 0;
    if (batch_.size() + data.size() + 3 > kBiggest) {
        if (pipe_->send(batch_)) ++stats_.out, stats_.outBytes += batch_.size();
        else ++stats_.lost;
        batch_.clear();
    }
    batch_.push_back(uint8_t(channel));
    batch_.push_back(uint8_t(data.size()));
    batch_.push_back(uint8_t(data.size() >> 8));
    batch_.insert(batch_.end(), data.begin(), data.end());
    return data.size();
}

bool Relay::receive(size_t channel, std::vector<uint8_t>& out) {
    if (channel >= kChannels || inbox_[channel].empty()) return false;
    out = std::move(inbox_[channel].front());
    inbox_[channel].pop_front();
    return true;
}

}  // namespace f3net
