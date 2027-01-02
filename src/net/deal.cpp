#include "net/deal.h"

#include "net/wire.h"

namespace f3net {

std::vector<uint8_t> packDeal(const Deal& d) {
    Writer w;
    w.u8(uint32_t(d.what)), w.u8(uint32_t(d.why)), w.u8(d.more), w.u32(d.ref), w.u32(priced(d.what) || whole(d.what) ? uint32_t(d.price) : d.place);
    for (int i = 0; i < 3; ++i) w.f32(whole(d.what) ? (i ? 0.0f : float(d.given)) : d.pos[i]);
    const size_t n = std::min(d.items.size(), kMaxDealItems);
    w.u8(uint32_t(n));
    for (size_t i = 0; i < n; ++i) {
        const Goods& g = d.items[i];
        w.u32(g.form), w.u32(uint32_t(g.count)), w.part(g.condition, 1);
    }
    return w.out;
}

bool unpackDeal(const std::vector<uint8_t>& bytes, Deal& out) {
    using W = Deal::What;
    Reader r{bytes.data(), bytes.size()};
    out = {};
    const uint32_t what = r.u8(), why = r.u8(), more = r.u8();
    if (what < uint32_t(W::kTake) || what > uint32_t(W::kDealt) || why > uint32_t(Deal::Why::kNotAllowed) || more > 1) return false;
    out.what = W(what), out.why = Deal::Why(why), out.more = more != 0;
    out.ref = r.u32(), out.place = r.u32();
    for (float& v : out.pos) v = r.f32(4.0e6f);
    const uint32_t n = r.u8();
    if (!r.ok || n > kMaxDealItems) return false;
    for (uint32_t i = 0; i < n; ++i) {
        Goods g;
        g.form = r.u32();
        const uint32_t count = r.u32();
        g.condition = std::max(0.0f, r.part(1));
        if (!r.ok || !g.form || !count || count > uint32_t(kMaxGoods)) return false;
        g.count = int(count);
        out.items.push_back(g);
    }
    if (!r.ok || r.left) return false;
    if (priced(out.what)) {
        if (out.place > uint32_t(kMaxGoods)) return false;
        out.price = int(out.place), out.place = 0;
        return out.ref && out.items.size() == 1 && !more && !why;
    }
    if (whole(out.what)) {
        const int64_t price = int32_t(out.place), given = int64_t(out.pos[0]);
        if (price > kMaxGoods || price < -kMaxGoods || float(given) != out.pos[0] || given < 0 || given > int64_t(n)) return false;
        out.price = int(price), out.given = int(given), out.place = 0, out.pos[0] = 0;
        return out.ref && n && !more && !why;
    }
    switch (out.what) {
        case W::kDoorOpen: case W::kDoorClosed:
            return out.ref && !n && !out.place && !more && !why;
        case W::kDrop: return out.items.size() == 1 && out.place;
        case W::kPlaced: return out.items.size() == 1 && out.place && out.ref;
        case W::kTake: return out.items.size() == 1 && out.ref;
        case W::kTakeFrom: case W::kPutIn: case W::kGiven: return !out.items.empty() && out.ref;
        default: return out.ref != 0;
    }
}

}  // namespace f3net
