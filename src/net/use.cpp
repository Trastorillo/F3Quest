#include "net/use.h"

#include "net/wire.h"

namespace f3net {

std::vector<uint8_t> packUse(const Use& u) {
    Writer w;
    w.u8(kUseTag), w.u8(uint32_t(u.what)), w.u8(uint32_t(u.why)), w.u32(u.ref), w.u32(u.form), w.u32(u.value);
    if (u.what == Use::What::kScreen) {
        const size_t n = std::min(u.options.size(), kMaxOptions);
        w.u8(uint32_t(u.view)), w.u32(u.from), w.u8(u.line), w.u8(u.deeper), w.u8(uint32_t(n));
        for (size_t i = 0; i < n; ++i) w.u8(u.options[i]);
    }
    return w.out;
}

bool unpackUse(const std::vector<uint8_t>& bytes, Use& out) {
    using W = Use::What;
    if (bytes.empty() || bytes[0] != kUseTag) return false;
    Reader r{bytes.data() + 1, bytes.size() - 1};
    out = {};
    const uint32_t what = r.u8(), why = r.u8();
    if (what < uint32_t(W::kDoor) || what > uint32_t(W::kTell) || why > uint32_t(Use::Why::kNotAllowed)) return false;
    out.what = W(what), out.why = Use::Why(why), out.ref = r.u32(), out.form = r.u32(), out.value = r.u32();
    if (out.what == W::kScreen) {
        const uint32_t view = r.u8();
        out.from = r.u32(), out.line = uint8_t(r.u8());
        const uint32_t deeper = r.u8(), n = r.u8();
        if (view > uint32_t(Use::View::kPage) || deeper > 1 || n > kMaxOptions) return false;
        out.view = Use::View(view), out.deeper = deeper != 0;
        for (uint32_t i = 0; i < n; ++i) out.options.push_back(uint8_t(r.u8()));
        if (out.view != Use::View::kMenu && !out.from) return false;
    }
    if (!r.ok || r.left || !out.ref) return false;
    switch (out.what) {
        case W::kDoor: case W::kUnlocked: return out.value <= 1;
        case W::kChoose: return out.form && out.value <= Use::kExit;
        case W::kScreen: case W::kTell: return out.form != 0;
        case W::kNo: return out.value <= 255;
        case W::kLock: return (out.value & 0xFF) <= 1 && out.value <= 0xFFFF;
        default: return true;
    }
}

}  // namespace f3net
