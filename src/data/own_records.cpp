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

}  // namespace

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
}

}  // namespace f3
