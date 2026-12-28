#include "net/desk.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <sstream>
#include <vector>

#include "net/protocol.h"

namespace f3net {
namespace {
std::vector<std::string> split(const std::string& s) {
    std::vector<std::string> out;
    std::istringstream in(s);
    for (std::string f; std::getline(in, f, '\t');) out.push_back(f);
    return out;
}
bool isWho(const std::string& s) { return s.size() == 16 && s.find_first_not_of("0123456789abcdef") == std::string::npos; }
}  // namespace

bool readReport(const std::string& line, LiveReport& out) {
    const std::vector<std::string> f = split(line);
    if (f.size() != 11 || f[0] != "report") return false;
    LiveReport r;
    r.code = cleanCode(f[1]), r.who = f[2], r.level = std::clamp(std::atoi(f[3].c_str()), 1, 99);
    r.name = cleanName(f[4]), r.place = cleanName(f[5]), r.version = cleanName(f[6]);
    r.space = uint32_t(std::strtoul(f[7].c_str(), nullptr, 16));
    for (size_t i = 0; i < 3; ++i) {
        r.pos[i] = std::strtof(f[8 + i].c_str(), nullptr);
        if (!std::isfinite(r.pos[i]) || std::fabs(r.pos[i]) > 1e7f) return false;
    }
    if (r.code.empty() || r.name.empty() || !isWho(r.who)) return false;
    out = std::move(r);
    return true;
}

void Desk::stop() {
    if (serving_) say("off");
    if (pipe_ && (asking_ || serving_)) pipe_->close();
    asking_ = serving_ = open_ = has_ = refused_ = false;
    status_ = Status::kClosed;
    askedAt_ = retryAt_ = -1, wait_ = 2;
}

void Desk::ask(double now, const std::string& key) {
    if (!available() || serving_ || asking_ || (askedAt_ >= 0 && now - askedAt_ < kEvery)) return;
    asking_ = true, askedAt_ = now;
    pipe_->open(server_ + "/dev", "guest", key);
}

void Desk::tell(const char* what) {
    if (!has_) return;
    say(std::string(what) + "\n" + report_.code);
    has_ = false;
}

void Desk::serve(double now, bool on, const std::string& list, const std::string& key) {
    if (!available()) return;
    if (!on) {
        if (serving_) stop();
        return;
    }
    if (serving_ && mine_ == list) {
        if (retryAt_ >= 0 && now >= retryAt_) retryAt_ = -1, pipe_->open(server_ + "/dev", "host", key);
        return;
    }
    stop();
    serving_ = true, mine_ = list;
    pipe_->open(server_ + "/dev", "host", key);
}

bool Desk::update(double now) {
    if (!pipe_ || (!asking_ && !serving_)) return false;
    bool changed = false;
    const Pipe::State s = pipe_->state();
    if (serving_ && s == Pipe::State::kOpen && !open_) open_ = changed = true, heard_ = refused_ = false, wait_ = 2, say("on\n" + mine_);
    Pipe::Message m;
    while (pipe_->receive(m)) {
        if (!m.text) continue;
        const std::string word(m.bytes.begin(), m.bytes.end());
        if (serving_) {
            has_ = readReport(word, report_);
            changed = heard_ = true;
            continue;
        }
        const std::vector<std::string> f = split(word);
        const Status was = status_;
        status_ = f.size() == 3 && f[0] == "open" ? Status::kOpen : word == "busy" ? Status::kBusy : Status::kClosed;
        if (status_ == Status::kOpen) list_ = f[1], who_ = f[2];
        asking_ = false;
        pipe_->close();
        return status_ != was;
    }
    if (serving_) {
        if (s != Pipe::State::kClosed || retryAt_ >= 0) return changed;
        refused_ = pipe_->why() == 403;
        open_ = has_ = heard_ = false;
        wait_ = refused_ ? kLongestWait : std::min(wait_ * 1.6, kLongestWait);
        retryAt_ = now + wait_;
        return true;
    }
    if (s != Pipe::State::kClosed && now - askedAt_ < kPatience) return changed;
    pipe_->close();
    asking_ = false, status_ = Status::kClosed;
    return true;
}

}  // namespace f3net
