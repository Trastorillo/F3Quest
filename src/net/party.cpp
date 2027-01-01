#include "net/party.h"

#include "net/wire.h"

namespace f3net {
namespace {

constexpr size_t kMaxButtons = 100;

void put(Writer& w, const std::string& s) {
    const size_t n = std::min<size_t>(s.size(), 16000);
    w.u16(uint32_t(n));
    for (size_t i = 0; i < n; ++i) w.u8(uint8_t(s[i]));
}
std::string text(Reader& r) {
    const size_t n = r.u16();
    if (n > r.left) return r.ok = false, std::string();
    std::string s(reinterpret_cast<const char*>(r.p), n);
    r.p += n, r.left -= n;
    return s;
}
void put(Writer& w, const std::vector<uint16_t>& all) {
    w.u8(uint32_t(all.size()));
    for (uint16_t v : all) w.u16(v);
}
std::vector<uint16_t> list(Reader& r) {
    std::vector<uint16_t> out(r.u8());
    for (uint16_t& v : out) v = uint16_t(r.u16());
    return out;
}

}  // namespace

std::vector<uint8_t> packParty(const Party& p) {
    Writer w;
    w.u8(kPartyTag), w.u8(uint32_t(p.what)), w.u32(p.a), w.u32(p.b), w.u32(p.c);
    w.out.insert(w.out.end(), p.bytes.begin(), p.bytes.begin() + long(std::min(p.bytes.size(), kPartyPiece)));
    return w.out;
}

bool unpackParty(const std::vector<uint8_t>& bytes, Party& out) {
    using W = Party::What;
    if (bytes.empty() || bytes[0] != kPartyTag) return false;
    Reader r{bytes.data() + 1, bytes.size() - 1};
    const uint32_t what = r.u8();
    if (what < uint32_t(W::kPick) || what > uint32_t(W::kRaise)) return false;
    out = {};
    out.what = W(what), out.a = r.u32(), out.b = r.u32(), out.c = r.u32();
    if (!r.ok || r.left > kPartyPiece) return false;
    out.bytes.assign(r.p, r.p + r.left);
    const bool pieces = out.what == W::kHero || out.what == W::kMenu, quest = out.what == W::kQuest;
    if (pieces ? out.bytes.empty() : !quest && !out.bytes.empty()) return false;
    switch (out.what) {
        case W::kXp: return out.a <= 100000 && int32_t(out.b) > -100000 && int32_t(out.b) < 100000;
        case W::kReload: return true;
        case W::kNo: return out.a <= 1;
        case W::kDown: return (out.a == 1 || out.a == 2) && out.b <= 2;
        case W::kRaise: return out.a == 1 || out.a == 2;
        default: return out.a != 0;
    }
}

std::vector<Party> cut(Party::What what, uint32_t a, const std::vector<uint8_t>& all) {
    std::vector<Party> out;
    for (size_t at = 0; at < all.size(); at += kPartyPiece)
        out.push_back({what, a, uint32_t(at), uint32_t(all.size()), {all.begin() + long(at), all.begin() + long(std::min(all.size(), at + kPartyPiece))}});
    return out;
}

bool Pieces::add(const Party& p, size_t most) {
    if (!p.b) a = p.a, bytes.clear();
    if (p.a != a || p.b != bytes.size() || p.c > most || p.b + p.bytes.size() > p.c) return bytes.clear(), a = 0, false;
    bytes.insert(bytes.end(), p.bytes.begin(), p.bytes.end());
    return bytes.size() == p.c;
}

std::vector<uint8_t> packMenu(const PartyMenu& m) {
    Writer w;
    w.u8(m.dialogue), put(w, m.title), put(w, m.text);
    const size_t n = std::min(m.buttons.size(), kMaxButtons);
    w.u8(uint32_t(n));
    for (size_t i = 0; i < n; ++i) put(w, m.buttons[i]);
    return w.out;
}

bool unpackMenu(const std::vector<uint8_t>& bytes, PartyMenu& out) {
    Reader r{bytes.data(), bytes.size()};
    out = {};
    const uint32_t kind = r.u8();
    out.dialogue = kind == 1, out.title = text(r), out.text = text(r);
    const size_t n = r.u8();
    if (kind > 1 || !n || n > kMaxButtons) return false;
    for (size_t i = 0; i < n && r.ok; ++i) out.buttons.push_back(text(r));
    return r.ok && !r.left;
}

std::vector<uint8_t> packQuest(const PartyQuest& q) {
    if (q.done.size() > 255 || q.shown.size() > 255 || q.met.size() > 255) return {};
    Writer w;
    w.u8(uint32_t(q.running) | uint32_t(q.completed) << 1), w.u16(uint32_t(q.stage + 1));
    put(w, q.done), put(w, q.shown), put(w, q.met);
    return w.out.size() <= kPartyPiece ? w.out : std::vector<uint8_t>();
}

bool unpackQuest(const std::vector<uint8_t>& bytes, PartyQuest& out) {
    Reader r{bytes.data(), bytes.size()};
    const uint32_t flags = r.u8();
    out = {};
    out.running = flags & 1, out.completed = flags & 2, out.stage = int(r.u16()) - 1;
    out.done = list(r), out.shown = list(r), out.met = list(r);
    return r.ok && !r.left && flags < 4;
}

}  // namespace f3net
