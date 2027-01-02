#include "net/scene.h"

#include "net/wire.h"

namespace f3net {

std::vector<uint8_t> packScene(const SceneNews& n) {
    Writer w;
    w.u8(kSceneTag), w.u8(uint32_t(n.what)), w.u32(n.ref), w.u32(n.value), w.u32(n.place);
    for (float v : n.pos) w.f32(v);
    for (float v : n.rot) w.f32(v);
    if (n.what == SceneNews::What::kSay) w.u32(n.voice), w.u32(n.listener), w.u8(n.line), w.u8(n.talk);
    return w.out;
}

bool unpackScene(const std::vector<uint8_t>& bytes, SceneNews& out) {
    using W = SceneNews::What;
    if (bytes.empty() || bytes[0] != kSceneTag) return false;
    Reader r{bytes.data() + 1, bytes.size() - 1};
    out = {};
    const uint32_t what = r.u8();
    if (what < uint32_t(W::kAnim) || what > uint32_t(W::kHunt)) return false;
    out.what = W(what), out.ref = r.u32(), out.value = r.u32(), out.place = r.u32();
    for (float& v : out.pos) v = r.f32(4.0e6f);
    for (float& v : out.rot) v = r.f32(1.0e4f);
    if (out.what == W::kSay) {
        out.voice = r.u32(), out.listener = r.u32(), out.line = uint8_t(r.u8());
        const uint32_t talk = r.u8();
        if (talk > 1) return false;
        out.talk = talk != 0;
    }
    if (!r.ok || r.left) return false;
    switch (out.what) {
        case W::kRuin: return true;
        case W::kHunt: return out.value <= 5 && (out.ref || !out.value);
        case W::kWhale: return (out.value & 0xFF) < 10 && (out.value >> 8 & 0xFF) < 10 && out.value < 0x20000 && out.place;
        case W::kToast: return out.value <= 1;
        case W::kAnim: return out.ref && out.value < 256;
        case W::kShow: return out.ref && out.value <= 1;
        case W::kMove: return out.ref && out.place;
        case W::kSound: return out.ref && out.value;
        case W::kSay: return out.ref && out.value && out.place;
        default: return out.ref != 0;
    }
}

}  // namespace f3net
