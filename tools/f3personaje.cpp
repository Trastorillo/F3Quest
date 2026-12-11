// Órdenes de f3info del personaje del jugador: valores de actor, inventario y menús (S.P.E.C.I.A.L., habilidades
// destacadas, Pip-Boy). Todo se lee de los datos del usuario; aquí solo se imprimen recuentos y nombres.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#include "data/esm.h"

using namespace f3;

namespace {

void hexdump(const uint8_t* p, uint32_t n) {
    for (uint32_t i = 0; i < n; ++i) std::printf("%02X%s", p[i], (i % 4 == 3) ? " " : "");
}

const Record* findRecord(const EsmFile& esm, const char* s) {
    const Record* r = esm.byEditorId(s);
    if (!r) r = esm.byFormId(uint32_t(std::strtoul(s, nullptr, 16)));
    return r;
}

// Subregistros de un registro: tipo, tamaño, texto si lo parece y bytes
int dumpRecord(const EsmFile& esm, const Record& r) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm.subRecords(r, subs, scratch)) return 1;
    std::printf("== %s %08X %s flags=%08X\n", fourccStr(r.type).c_str(), r.formId, esm.editorId(r).c_str(), r.flags);
    for (const SubRecord& s : subs) {
        std::printf("  %s %4u  ", fourccStr(s.type).c_str(), s.size);
        bool text = s.size > 1 && s.data[s.size - 1] == 0;
        for (uint32_t i = 0; text && i + 1 < s.size; ++i)
            if (s.data[i] < 0x20 || s.data[i] >= 0x7F) text = false;
        if (text) std::printf("\"%.*s\"", int(s.size - 1), reinterpret_cast<const char*>(s.data));
        else hexdump(s.data, s.size < 96 ? s.size : 96);
        std::printf("\n");
    }
    return 0;
}

}  // namespace

int personajeCommand(const std::string& cmd, int argc, char** argv) {
    static const std::set<std::string> mine = {"registro", "registros"};
    if (!mine.count(cmd)) return -1;
    if (argc < 4) return 2;
    EsmFile esm;
    std::string err;
    if (!esm.load(argv[2], &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }

    if (cmd == "registro") {
        for (int a = 3; a < argc; ++a) {
            const Record* r = findRecord(esm, argv[a]);
            if (!r) { std::printf("%s: no está\n", argv[a]); continue; }
            dumpRecord(esm, *r);
        }
        return 0;
    }
    if (cmd == "registros") {
        // registros <esm> <TIPO> [máximo]: todos los de un tipo
        uint32_t t = fourcc("XXXX");
        if (std::strlen(argv[3]) == 4) std::memcpy(&t, argv[3], 4);
        int maxN = argc > 4 ? std::atoi(argv[4]) : 1000000, n = 0;
        for (const Record& r : esm.records())
            if (r.type == t && n++ < maxN) dumpRecord(esm, r);
        std::printf("%d registros %s\n", n, argv[3]);
        return 0;
    }
    return -1;
}
