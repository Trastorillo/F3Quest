#include "world/furniture.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "data/bsa.h"
#include "data/esm.h"
#include "world/actor.h"
#include "world/door_anim.h"

namespace f3 {

namespace {

float setting(const EsmFile& esm, int type, const char* what) {
    char name[48];
    std::snprintf(name, sizeof name, "fFurnitureMarker%02d%s", type, what);
    const Record* r = esm.byEditorId(name);
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    float v = 0;
    if (r && r->type == fourcc("GMST") && esm.subRecords(*r, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc("DATA") && s.size >= 4) std::memcpy(&v, s.data, 4);
    return v;
}

}  // namespace

namespace {
bool readModel(const EsmFile& esm, const GameData& data, const Record& r, std::vector<uint8_t>& buf) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm.subRecords(r, subs, scratch)) return false;
    std::string path;
    for (const SubRecord& s : subs)
        if (s.type == fourcc("MODL")) path.assign(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size));
    return !path.empty() && data.read(BsaArchive::normalize("meshes\\" + path), buf);
}
}  // namespace

bool furnitureMarks(const EsmFile& esm, const GameData& data, uint32_t base, std::vector<FurnitureMarker>& out) {
    out.clear();
    const Record* r = esm.byFormId(base);
    std::vector<uint8_t> buf;
    return r && r->type == fourcc("FURN") && readModel(esm, data, *r, buf) && loadFurnitureMarkers(buf.data(), buf.size(), out);
}

float modelGroupTime(const EsmFile& esm, const GameData& data, uint32_t base, int group) {
    const char* name = DoorAnimator::groupName(group);
    const Record* r = esm.byFormId(base);
    std::vector<uint8_t> buf;
    NifSequences seqs;
    if (!name || !r || !readModel(esm, data, *r, buf) || !loadNifSequences(buf.data(), buf.size(), seqs)) return -1;
    const NifSequence* q = seqs.findAny(name);
    return q && q->anim.duration > 0 ? DoorAnimator::lasts(q->anim) : -1.0f;
}

int modelRestGroup(const EsmFile& esm, const GameData& data, uint32_t base) {
    const Record* r = esm.byFormId(base);
    std::vector<uint8_t> buf;
    NifSequences seqs;
    if (!r || !readModel(esm, data, *r, buf) || !loadNifSequences(buf.data(), buf.size(), seqs)) return -1;
    for (int group : {2, 0})
        if (const NifSequence* q = seqs.findAny(DoorAnimator::groupName(group)); q && q->anim.duration > 0 && q->anim.cycle != 2) return group;
    return -1;
}

std::vector<SeatSpot> seatSpots(const EsmFile& esm, uint32_t base, const std::vector<FurnitureMarker>& marks) {
    std::vector<SeatSpot> out;
    const Record* r = esm.byFormId(base);
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    uint32_t mask = 0;
    if (r && esm.subRecords(*r, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc("MNAM") && s.size >= 4) std::memcpy(&mask, s.data, 4);
    for (size_t i = 0; i < marks.size() && i < 30; ++i) {
        const FurnitureMarker& m = marks[i];
        if ((mask & 0x3FFFFFFF) && !(mask & (1u << i))) continue;
        SeatSpot s;
        s.type = m.id;
        std::memcpy(s.mark, m.offset, sizeof(s.mark));
        std::memcpy(s.pos, m.offset, sizeof(s.pos));
        s.markYaw = s.yaw = m.heading;
        if (s.bed() || s.seat()) {  // los demás se quedan en la marca
            const float dx = setting(esm, s.type, "DeltaX"), dy = setting(esm, s.type, "DeltaY");
            const float c = std::cos(m.heading), n = std::sin(m.heading);
            s.pos[0] += c * dx + n * dy;
            s.pos[1] += -n * dx + c * dy;
            s.yaw = std::remainder(m.heading + setting(esm, s.type, "HeadingDelta"), 6.2831853f);
        }
        out.push_back(s);
    }
    return out;
}

SeatSpot placeSeat(const SeatSpot& l, const float at[3], float yaw) {
    SeatSpot s = l;
    const float c = std::cos(yaw), n = std::sin(yaw);  // horario desde +Y
    auto put = [&](const float* p, float* o) {
        o[0] = at[0] + c * p[0] + n * p[1];
        o[1] = at[1] - n * p[0] + c * p[1];
        o[2] = at[2] + p[2];
    };
    put(l.mark, s.mark);
    put(l.pos, s.pos);
    s.markYaw = std::remainder(l.markYaw + yaw, 6.2831853f);
    s.yaw = std::remainder(l.yaw + yaw, 6.2831853f);
    return s;
}

}  // namespace f3
