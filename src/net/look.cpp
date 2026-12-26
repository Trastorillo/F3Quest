#include "net/look.h"

#include "net/protocol.h"
#include "net/wire.h"

namespace f3net {

std::vector<uint8_t> packLook(const Look& l) {
    Writer w;
    const std::string name = cleanName(l.name);
    const bool face = l.hasFace && l.face.size() == kFaceNumbers;
    w.u8(kLookTag), w.u8(uint32_t(name.size()));
    for (char c : name) w.u8(uint8_t(c));
    w.u32(l.race), w.u32(l.hair), w.u32(l.eyes);
    w.u8((l.female ? 1 : 0) | (l.hasHairColor ? 2 : 0) | (face ? 4 : 0));
    for (float v : l.hairColor) w.f32(v);
    const size_t parts = std::min(l.headParts.size(), kMaxParts), worn = std::min(l.outfit.size(), kMaxOutfit);
    w.u8(uint32_t(parts));
    for (size_t i = 0; i < parts; ++i) w.u32(l.headParts[i]);
    if (face) for (float v : l.face) w.f32(v);
    w.u8(uint32_t(worn));
    for (size_t i = 0; i < worn; ++i) w.u32(l.outfit[i]);
    w.u32(l.weapon);
    return w.out;
}

bool unpackLook(const std::vector<uint8_t>& bytes, Look& out) {
    if (bytes.empty() || bytes[0] != kLookTag) return false;
    Reader r{bytes.data() + 1, bytes.size() - 1};
    out = {};
    const uint32_t letters = r.u8();
    if (letters > r.left) return false;
    for (uint32_t i = 0; i < letters; ++i) out.name += char(r.u8());
    out.name = cleanName(out.name);
    out.race = r.u32(), out.hair = r.u32(), out.eyes = r.u32();
    const uint32_t flags = r.u8();
    out.female = flags & 1, out.hasHairColor = flags & 2, out.hasFace = flags & 4;
    for (float& v : out.hairColor) v = r.f32(16);
    const uint32_t parts = r.u8();
    if (!r.ok || flags > 7 || parts > kMaxParts) return false;
    for (uint32_t i = 0; i < parts; ++i) out.headParts.push_back(r.u32());
    if (out.hasFace) for (size_t i = 0; i < kFaceNumbers; ++i) out.face.push_back(r.f32(1000));
    const uint32_t worn = r.u8();
    if (!r.ok || worn > kMaxOutfit) return false;
    for (uint32_t i = 0; i < worn; ++i) out.outfit.push_back(r.u32());
    out.weapon = r.u32();
    return r.ok && !r.left && out.race;
}

}  // namespace f3net
