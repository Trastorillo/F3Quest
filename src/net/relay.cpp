#include "net/relay.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <random>
#include <utility>

#include "net/protocol.h"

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

void Relay::start(Role r, const std::string& code, int seat) {
    leave();
    events_.clear();
    role_ = r, seat_ = seat;
    wanted_ = code;
    wait_ = kFirstWait;
    direct_.start(r == kHost);
    connect();
}

std::string Relay::key() {
    if (key_.empty()) key_ = randomKey();
    if (id_.empty()) id_ = randomKey();
    return key_ + id_;
}

std::string Relay::devKey() {
    const bool safe = server_.compare(0, 6, "wss://") == 0 || server_.compare(0, 14, "ws://localhost") == 0 || server_.compare(0, 14, "ws://127.0.0.1") == 0;
    return key() + (safe && devKey_.size() == 64 ? devKey_ : "");
}

void Relay::host() {
    if (available()) start(kHost, randomCode());
}

void Relay::hostSeat(const Relay& first, int seat) {
    if (!available() || !first.hosting() || first.code().empty()) return;
    key_ = first.key_, id_ = first.id_;  // las mismas cifras: así sabe el servidor que es el dueño de la sala
    const std::string code = first.code();
    start(kHost, code, seat);
    card_.clear(), report_.clear();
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
        if (role_ == kHost && in_ && !report_.empty()) pipe_->send({kReport});  // se retira
        pipe_->close();
        direct_.stop();
    }
    role_ = kNone;
    in_ = other_ = been_ = trying_ = told_ = false;
    seat_ = 0;
    code_.clear(), wanted_.clear(), batch_.clear(), who_.clear(), shown_.clear(), report_.clear();
    dev_ = false;
    cardAt_ = reportAt_ = -1;
    retryAt_ = outSince_ = -1;
    for (auto& q : inbox_) q.clear();
}

void Relay::connect() {
    trying_ = true;
    retryAt_ = -1;
    static constexpr const char* kSeat[kGuests] = {"", "/third", "/fourth"};
    pipe_->open(server_ + "/room/" + wanted_ + kSeat[seat_], role_ == kHost ? "host" : "guest", devKey());
}

void Relay::failed(double now) {
    const int why = pipe_->why();
    if (in_) say("internet: se ha cortado (" + std::to_string(why) + ")"), wait_ = 0.5, outSince_ = now;
    in_ = other_ = trying_ = false;
    batch_.clear();
    if (role_ == kGuest && !been_ && why == 409 && seat_ + 1 < kGuests) {  // ocupada, pero puede que haya otra
        ++seat_;
        return connect();
    }
    if (role_ == kHost) {
        if (seat_) {  // la que cuenta es la primera: esta, en cuanto se pueda
        } else if (why == 409) {  // ese código ya lo tiene otro
            wanted_ = randomCode();
            code_.clear();
        } else if (!been_ && !told_) {
            told_ = true;
            events_.push_back(Event::kNoServer);
        }
    } else if (!been_ || (outSince_ >= 0 && now - outSince_ > kStay && !direct_.up())) {
        const bool first = !been_, full = why == 409 || (seat_ && why);  // ahí, 404: no admite a más; y un servidor de antes contesta otra cosa
        leave();
        if (first) events_.push_back(full ? Event::kFull : why == 404 ? Event::kNobody : Event::kNoServer);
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
        if (channel > kOffers || !n || n > m.size() - at) return;
        std::vector<uint8_t> data(m.begin() + long(at), m.begin() + long(at + n));
        if (channel == kOffers) direct_.takeOffer(data);
        else keep(channel, std::move(data));
        at += n;
    }
}

void Relay::keep(size_t channel, std::vector<uint8_t> data) {
    if (channel >= kChannels || data.empty()) return;
    auto& q = inbox_[channel];
    if (q.size() >= kWaiting) q.pop_front();
    q.push_back(std::move(data));
}

void Relay::talk(double now) {
    const bool was = direct_.up(), knew = direct_.knowsOutside();
    direct_.present(in_ && other_ && allowed_);
    direct_.update(now, [this](size_t channel, std::vector<uint8_t> data) { keep(channel, std::move(data)); });
    std::vector<uint8_t> offer;
    if (in_ && other_ && allowed_ && direct_.nextOffer(offer)) batch(kOffers, offer);
    if (!knew && direct_.knowsOutside()) say("internet: se sabe la dirección de fuera");  // cuál, no: el registro se comparte
    if (was != direct_.up()) say(was ? "internet: por el servidor" : "internet: conexión directa");
}

void Relay::showCard(double now) {
    if (role_ != kHost || !in_ || card_.empty()) return;
    if (cardAt_ >= 0 && now - cardAt_ < (card_ == shown_ ? kCardAgain : kCardEvery)) return;
    std::vector<uint8_t> m = {kCard};
    m.insert(m.end(), card_.begin(), card_.end());
    cardAt_ = now, shown_ = card_;
    if (m.size() <= kBiggest) pipe_->send(m);
}

void Relay::showReport(double now) {
    if (role_ != kHost || !in_ || report_.empty() || (reportAt_ >= 0 && now - reportAt_ < kCardAgain)) return;
    std::vector<uint8_t> m = {kReport};
    m.insert(m.end(), report_.begin(), report_.end());
    reportAt_ = now;
    if (m.size() <= kBiggest) pipe_->send(m);
}

void Relay::update(double now) {
    if (role_ == kNone) return;
    if (retryAt_ >= 0) {
        if (now >= retryAt_) connect();
        return talk(now);
    }
    // Antes de mirar si se ha cortado, lo que llegara a tiempo
    const Pipe::State s = pipe_->state();
    if (s == Pipe::State::kOpen && !in_) {
        in_ = true, trying_ = false, other_ = false, told_ = false;
        wait_ = kFirstWait, outSince_ = -1;
        const bool isNew = code_ != wanted_;
        code_ = wanted_;
        been_ = true;
        cardAt_ = reportAt_ = -1;
        say("internet: dentro de la sala");  // el código, no: el registro se comparte
        if (isNew) events_.push_back(Event::kIn);
    }
    Pipe::Message m;
    while (in_ && pipe_->receive(m)) {
        if (!m.text) { take(m.bytes); continue; }
        const std::string word(m.bytes.begin(), m.bytes.end());
        if (word.compare(0, 5, "here ") == 0) {
            const bool was = std::exchange(other_, true);
            who_ = word.substr(5, 16);
            dev_ = word.size() > 21 && word.compare(21, std::string::npos, " dev") == 0;
            if (!was && role_ == kHost) events_.push_back(Event::kHere);
        }
        if (word == "unlisted") events_.push_back(Event::kUnlisted);
        if (word == "gone") other_ = false;
        if (word.compare(0, 7, "report ") == 0 && !report_.empty()) {
            const std::string what = word.substr(7);
            if (what.compare(0, 5, "wait ") == 0) reportWait_ = std::clamp(std::atoi(what.c_str() + 5), 1, 60), events_.push_back(Event::kReportWait);
            else events_.push_back(what == "ok" ? Event::kReportOk : what == "busy" ? Event::kReportBusy : what == "other" ? Event::kReportOther : what == "off" ? Event::kReportOff : what == "no" ? Event::kReportNo : Event::kReportClosed);
        }
    }
    if (s == Pipe::State::kClosed) failed(now);
    if (role_ != kNone) showCard(now), showReport(now), talk(now);
}

void Relay::flush(double now, bool all) {
    if (batch_.empty() || (!all && now < flushAt_)) return;
    flushAt_ = now + kFlush;
    if (in_ && pipe_->send(batch_)) ++stats_.out, stats_.outBytes += batch_.size();
    else ++stats_.lost;
    batch_.clear();
}

size_t Relay::send(size_t channel, const std::vector<uint8_t>& data, bool sure) {
    if (!friendHere() || channel >= kChannels || data.empty() || data.size() + 3 > kBiggest) return 0;
    if (!(sure && in_ && other_) && direct_.up() && data.size() <= kMaxPacket) direct_.send(channel, data), ++stats_.direct;
    else if (in_ && other_) batch(channel, data);
    else return 0;
    return data.size();
}

void Relay::batch(size_t channel, const std::vector<uint8_t>& data) {
    if (batch_.size() + data.size() + 3 > kBiggest) {
        if (pipe_->send(batch_)) ++stats_.out, stats_.outBytes += batch_.size();
        else ++stats_.lost;
        batch_.clear();
    }
    batch_.push_back(uint8_t(channel));
    batch_.push_back(uint8_t(data.size()));
    batch_.push_back(uint8_t(data.size() >> 8));
    batch_.insert(batch_.end(), data.begin(), data.end());
}

bool Relay::receive(size_t channel, std::vector<uint8_t>& out) {
    if (channel >= kChannels || inbox_[channel].empty()) return false;
    out = std::move(inbox_[channel].front());
    inbox_[channel].pop_front();
    return true;
}

}  // namespace f3net
