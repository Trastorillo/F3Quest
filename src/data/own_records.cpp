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
}

}  // namespace f3
