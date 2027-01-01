#include "data/own_records.h"

#include <cstring>
#include <string>
#include <vector>

#include "data/esm.h"

namespace f3 {
namespace {

struct Fields {
    std::vector<uint8_t> out;
    void raw(const char (&type)[5], const void* p, size_t n) {
        const uint8_t head[6] = {uint8_t(type[0]), uint8_t(type[1]), uint8_t(type[2]), uint8_t(type[3]), uint8_t(n), uint8_t(n >> 8)};
        out.insert(out.end(), head, head + 6);
        const uint8_t* b = static_cast<const uint8_t*>(p);
        out.insert(out.end(), b, b + n);
    }
    void text(const char (&type)[5], const std::string& s) { raw(type, s.c_str(), s.size() + 1); }
};

// Un vagabundo con la cara de uno de los mendigos del juego, que sale de la copia de cada uno, y la ropa de otro. Sin sus
// guiones, bandos, paquetes ni voz
void addWanderer(EsmFile& esm) {
    const Record* from = esm.byFormId(0x000C6E95);
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!from || from->type != fourcc("NPC_") || !esm.subRecords(*from, subs, scratch)) return;
    Fields f;
    f.text("EDID", "F3QWanderer");
    for (const SubRecord& s : subs) {
        const std::string t = fourccStr(s.type);
        if (t == "EDID" || t == "SNAM" || t == "VTCK" || t == "SCRI" || t == "CNTO" || t == "COED" || t == "PKID" || t == "TPLT" || t == "INAM") continue;
        if (t == "FULL") {
            f.text("FULL", "TrAsToRiLlo");
            continue;
        }
        std::vector<uint8_t> d(s.data, s.data + s.size);
        if (t == "ACBS" && d.size() >= 24) d[0] |= 2, d[22] = d[23] = 0;  // no se le puede matar; nada de plantilla
        if (t == "AIDT" && !d.empty()) d[0] = 0;                          // no ataca a nadie
        const char type[5] = {t[0], t[1], t[2], t[3], 0};
        f.raw(type, d.data(), d.size());
    }
    const uint32_t clothes[2] = {0x0001CBDB, 1};  // Wasteland Settler Outfit
    f.raw("CNTO", clothes, sizeof clothes);
    f.raw("PKID", &kWandererWalk, 4);
    esm.addOwn(fourcc("NPC_"), kWandererBase, f.out);

    Fields w;
    w.text("EDID", "F3QWandererWalk");
    uint8_t kind[12] = {};
    kind[4] = 5;  // pasear
    w.raw("PKDT", kind, sizeof kind);
    const uint32_t around[3] = {0, kMegatonBomb, 1500};
    w.raw("PLDT", around, sizeof around);
    const uint8_t always[8] = {0xFF, 0xFF, 0, 0xFF, 0, 0, 0, 0};
    w.raw("PSDT", always, sizeof always);
    esm.addOwn(fourcc("PACK"), kWandererWalk, w.out);
}

// ---- El museo. Los modelos son todos del juego, de la copia de cada uno
constexpr uint32_t kGalleryCell = 0x00000F31;  // la celda (-29, 15) del Yermo
constexpr float kRadian = 3.14159265f / 180;

struct Builder {
    EsmFile& esm;
    uint32_t next = kMuseumRefs;
    void put(uint32_t base, float x, float y, float z, float yaw, float scale = 1, uint32_t cell = kMuseumCell, float radius = 0, float pitch = 0, float roll = 0) {
        Fields f;
        f.raw("NAME", &base, 4);
        if (scale != 1) f.raw("XSCL", &scale, 4);
        if (radius > 0) f.raw("XRDS", &radius, 4);
        const float at[6] = {x, y, z, pitch * kRadian, roll * kRadian, yaw * kRadian};
        f.raw("DATA", at, sizeof at);
        esm.addOwn(fourcc("REFR"), next++, f.out, cell);
    }
    // to: la del otro lado; land, turn: dónde se aparece al cruzarla
    void door(uint32_t ref, uint32_t base, const float at[3], float yaw, uint32_t to, const float land[3], float turn, uint32_t cell, uint32_t flags) {
        Fields f;
        f.raw("NAME", &base, 4);
        uint8_t go[28] = {};
        const float there[6] = {land[0], land[1], land[2], 0, 0, turn * kRadian};
        std::memcpy(go, &to, 4), std::memcpy(go + 4, there, sizeof there);
        f.raw("XTEL", go, sizeof go);
        const float here[6] = {at[0], at[1], at[2], 0, 0, yaw * kRadian};
        f.raw("DATA", here, sizeof here);
        esm.addOwn(fourcc("REFR"), ref, f.out, cell, flags);
    }
};

void addMuseum(EsmFile& esm) {
    const Record* outside = esm.byFormId(kGalleryCell);
    if (!outside || outside->type != fourcc("CELL")) return;
    Fields c;
    c.text("EDID", kMuseumName);
    c.text("FULL", "Origami Museum");
    const uint8_t interior = 1;
    c.raw("DATA", &interior, 1);
    uint8_t light[40] = {};
    const uint8_t ambient[3] = {74, 68, 58}, along[3] = {22, 20, 18}, fog[3] = {20, 18, 15};
    std::memcpy(light, ambient, 3), std::memcpy(light + 4, along, 3), std::memcpy(light + 8, fog, 3);
    const float nearFar[2] = {600, 6000}, fade[3] = {1, 0, 1};
    std::memcpy(light + 12, nearFar, 8), std::memcpy(light + 28, fade, 12);
    c.raw("XCLL", light, sizeof light);
    esm.addOwn(fourcc("CELL"), kMuseumCell, c.out);

    Builder b{esm};
    constexpr uint32_t kCorner = 0x3BF2, kWall = 0x3AC0, kExit = 0x3AAF, kMid = 0x3AB0, kColumn = 0x3BEE, kStairs = 0x3AC2, kStraight = 0x402F, kHallEnd = 0x3A85, kDoor = 0x3A93;
    constexpr uint32_t kStandModel = 0x6F9A9, kWarm = 0x695C1, kSoft = 0x695BE;
    constexpr float T = kMuseumTile;
    constexpr int R = kMuseumRows, S = kMuseumSide;
    const float far = (R - 1) * T, side = S * T;
    b.put(kCorner, -side, 0, 0, 0), b.put(kCorner, -side, far, 0, 90), b.put(kCorner, side, far, 0, 180), b.put(kCorner, side, 0, 0, -90);
    for (int x = -S + 1; x < S; ++x) {
        b.put(x ? kWall : kExit, float(x) * T, 0, 0, 0);
        b.put(kWall, float(x) * T, far, 0, 180);
    }
    for (int y = 1; y < R - 1; ++y) {
        const float at = float(y) * T;
        b.put(kWall, -side, at, 0, 90), b.put(kWall, side, at, 0, -90);
        b.put(y == 1 || y == R - 2 ? kStairs : kStraight, 0, at, 0, y == R - 2 ? 180.0f : 0.0f);
        for (float x : {-T, T}) b.put(y % 2 ? kMid : kColumn, x, at, 0, y % 2 ? -90.0f : 0.0f);
    }
    // El pasillo de la entrada
    b.put(kHallEnd, 0, -T / 2, 0, 0), b.put(kHallEnd, 0, -T * 2.5f, 0, 180);
    // Las peanas, y una luz para cada dos
    for (int i = 0; i < kMuseumStands; ++i) {
        const MuseumStand s = museumStand(i);
        b.put(kStandModel, s.x, s.y, 0, s.yaw, 0.8f);
    }
    for (int y = 0; y < R; y += 2)
        for (float x : {-side + 90, side - 90}) b.put(kWarm, x, float(y) * T, 200, 0, 1, kMuseumCell, 420);
    b.put(kWarm, 0, far - 60, 200, 0, 1, kMuseumCell, 380);
    for (float y : {0.3f, 0.7f}) b.put(kSoft, 0, far * y, 30, 0, 1, kMuseumCell, 620), b.put(kSoft, 0, far * (y < 0.5f ? 0.12f : 0.88f), 250, 0, 1, kMuseumCell, 620);
    b.put(kSoft, 0, -T * 1.5f, 170, 0, 1, kMuseumCell, 400);

    const float in[3] = {0, -T * 2.5f, 0}, entry[3] = {0, -T * 2.5f + 100, 0};
    const float hatch[3] = {kMuseumAt[0], kMuseumAt[1], kMuseumAt[2] + 20}, out[3] = {kMuseumAt[0], kMuseumAt[1] + 150, kMuseumAt[2] + 24};
    b.door(kMuseumDoor, kDoor, in, 0, kMuseumHatch, out, 0, kMuseumCell, 0x400);
    b.door(kMuseumHatch, 0x60733, hatch, 0, kMuseumDoor, entry, 0, kGalleryCell, 0x400 | 0x800);  // 0x800: escondida al empezar
    // Unas piedras alrededor, que ya estaban ahí antes de que nadie la encontrase
    constexpr uint32_t kRock = 0x464C3, kFlat = 0x47A61;  // RockCanyon06 y 13
    const struct { uint32_t base; float x, y, z, yaw, scale, pitch, roll; } rocks[] = {
        {kRock, -150, -60, -15, 62, 0.96f, -15, 11}, {kRock, 118, -128, 0, 94, 0.72f, 12, 0}, {kFlat, 160, 40, -22, 131, 0.8f, 1, -5},
        {kRock, -40, -170, 0, 8, 1.07f, -8, 14},  {kFlat, -168, 96, 12, 20, 0.6f, -6, 7},
    };
    for (const auto& r : rocks) b.put(r.base, kMuseumAt[0] + r.x, kMuseumAt[1] + r.y, kMuseumAt[2] + r.z, r.yaw, r.scale, kGalleryCell, 0, r.pitch, r.roll);
}

void addLocker(EsmFile& esm) {
    Fields c;
    c.text("EDID", "F3QVertibirdHold");
    const uint8_t interior = 1;
    c.raw("DATA", &interior, 1);
    esm.addOwn(fourcc("CELL"), kLockerCell, c.out);
    Fields f;
    f.text("EDID", "F3QVertibirdLocker");
    f.text("FULL", "Vertibird Locker");
    f.text("MODL", "Clutter\\Footlocker\\Footlocker01.NIF");  // el que se ve en la cabina
    const uint8_t keeps[5] = {};  // sin vaciarse con los días
    f.raw("DATA", keeps, sizeof keeps);
    esm.addOwn(fourcc("CONT"), kLockerBase, f.out);
    Fields r;
    r.raw("NAME", &kLockerBase, 4);
    const float at[6] = {};
    r.raw("DATA", at, sizeof at);
    esm.addOwn(fourcc("REFR"), kLockerRef, r.out, kLockerCell);
}

}  // namespace

MuseumStand museumStand(int i) {
    constexpr float T = kMuseumTile, side = kMuseumSide * T, far = (kMuseumRows - 1) * T, in = 50;
    constexpr int along = kMuseumRows - 2;
    if (i < along) return {-side - in, float(i + 1) * T, 90};
    if ((i -= along) < along) return {side + in, float(i + 1) * T, 270};
    if ((i -= along) < 3) return {float(i - 1) * T, far + in, 180};
    if ((i -= 3) < 2) return {i ? T : -T, -in, 0};
    i -= 2;  // las esquinas
    return {i % 2 ? side + 25 : -side - 25, i < 2 ? -25 : far + 25, (i < 2 ? 45.0f : 135.0f) * (i % 2 ? -1.0f : 1.0f)};
}

void addOwnRecords(EsmFile& esm) {
    // El modelo y el dibujo, los de un objeto del juego: salen de la copia de cada uno
    Fields f;
    f.text("EDID", "F3QPowerArmorRepairKit");
    f.text("FULL", "Power Armor Repair Kit");
    f.text("MODL", "Clutter\\Junk\\9VoltBattery01.NIF");
    f.text("ICON", "Interface\\Icons\\PipboyImages\\Items\\items_fusion_cell.dds");
    const float weight = 1;
    f.raw("DATA", &weight, 4);
    uint8_t enit[20] = {};
    enit[0] = 200;  // valor en chapas
    enit[4] = 1;    // el valor es ese: no se calcula por sus efectos
    f.raw("ENIT", enit, sizeof enit);
    esm.addOwn(fourcc("ALCH"), kRepairKit, f.out);
    addWanderer(esm);
    addMuseum(esm);
    addLocker(esm);
}

}  // namespace f3
