// Órdenes de f3info para FaceGen (caras).
//   f3info facegen <Data> <NPC_ EditorID>...   monta cada NPC con y sin FaceGen y dice de dónde sale la textura
#include <cmath>
#include <cstdio>
#include <vector>

#include "data/dds.h"
#include <memory>
#include <string>

#include "data/bsa.h"
#include "data/esm.h"
#include "world/actor.h"
#include "world/cell.h"
#include "world/facegen.h"

using namespace f3;

namespace {

bool openFace(const std::string& dir, EsmFile& esm, GameData& gd) {
    std::string err;
    if (!esm.load(dir + "/Fallout3.esm", &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return false; }
    for (const char* n : {"Fallout - Meshes.bsa", "Fallout - Textures.bsa", "Fallout - Misc.bsa"}) {
        auto a = std::make_unique<BsaArchive>();
        if (!a->open(dir + "/" + n, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return false; }
        gd.addArchive(std::move(a));
    }
    return true;
}

// f3info facegen-egt <Data> <NPC>...: compara el mapa de detalle del juego (facemods) con Σ FGTS·EGT, con y sin
// voltear las filas y restando o no la cara media de la raza. Ajusta detalle = a + b·suma (recta) por canal.
int egtCheck(int argc, char** argv) {
    if (argc < 4) return 2;
    EsmFile esm;
    GameData gd;
    if (!openFace(argv[2], esm, gd)) return 1;
    for (int i = 3; i < argc; ++i) {
        const Record* r = esm.byEditorId(argv[i]);
        ActorLook l;
        if (!r || !readNpcLook(esm, *r, l)) { std::printf("%s: no\n", argv[i]); continue; }
        RaceInfo ri;
        readRace(esm, l.race, ri);
        Image fm;
        std::string src;
        if (!faceDetailMap(gd, "characters\\head\\headhuman.nif", l.face, r->formId, l.race, l.female, fm, &src) ||
            src == "egt") { std::printf("%s: sin facemods\n", argv[i]); continue; }
        std::string head = l.female ? "characters\\head\\headfemale.nif" : "characters\\head\\headhuman.nif";
        auto egt = FaceGenLibrary::get().egt(gd, head);
        if (!egt || egt->w != fm.width) { std::printf("%s: EGT %dx%d, facemods %dx%d\n", argv[i], egt ? egt->w : 0, egt ? egt->h : 0, fm.width, fm.height); continue; }
        std::printf("== %s (%s)\n", argv[i], src.c_str());
        for (int rel = 0; rel < 2; ++rel)
            for (int flip = 0; flip < 2; ++flip) {
                float ts[kFaceTS];
                for (int k = 0; k < kFaceTS; ++k) ts[k] = l.face.ts[k] - (rel ? ri.face[l.female ? 1 : 0].ts[k] : 0.0f);
                std::vector<float> s;
                egt->sum(ts, s, flip != 0);
                std::printf("  %s, %s:", rel ? "menos la raza" : "absoluto", flip ? "filas volteadas" : "filas tal cual");
                for (int c = 0; c < 3; ++c) {
                    double n = 0, sx = 0, sy = 0, sxx = 0, syy = 0, sxy = 0;
                    for (size_t p = 0; p < size_t(fm.width) * size_t(fm.height); ++p) {
                        double x = s[p * 3 + size_t(c)], y = fm.rgba[p * 4 + size_t(c)];
                        n += 1; sx += x; sy += y; sxx += x * x; syy += y * y; sxy += x * y;
                    }
                    double cov = sxy / n - sx / n * sy / n, vx = sxx / n - sx / n * sx / n, vy = syy / n - sy / n * sy / n;
                    double b = vx > 0 ? cov / vx : 0, a = sy / n - b * sx / n;
                    double corr = vx > 0 && vy > 0 ? cov / std::sqrt(vx * vy) : 0;
                    std::printf("  %c r=%.3f a=%.1f b=%.3f", "RGB"[c], corr, a, b);
                }
                std::printf("\n");
            }
    }
    return 0;
}

}  // namespace

int faceCommand(const std::string& cmd, int argc, char** argv) {
    if (cmd == "facegen-egt") return egtCheck(argc, argv);
    if (cmd != "facegen") return -1;
    if (argc < 4) return 2;
    std::string dir = argv[2], err;
    EsmFile esm;
    if (!esm.load(dir + "/Fallout3.esm", &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    GameData gd;
    for (const char* n : {"Fallout - Meshes.bsa", "Fallout - Textures.bsa", "Fallout - Misc.bsa"}) {
        auto a = std::make_unique<BsaArchive>();
        if (!a->open(dir + "/" + n, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        gd.addArchive(std::move(a));
    }
    if (auto c = FaceGenLibrary::get().controls(gd))
        std::printf("si.ctl: %zu controles de geometría simétrica, %zu asimétrica, %zu de textura\n", c->gs.size(),
                    c->ga.size(), c->ts.size());
    for (int i = 3; i < argc; ++i) {
        const Record* r = esm.byEditorId(argv[i]);
        if (!r || r->type != fourcc("NPC_")) { std::printf("%s: no es un NPC_\n", argv[i]); continue; }
        ActorLook look;
        readNpcLook(esm, *r, look);
        std::printf("== %s %08X: %s\n", argv[i], r->formId, describeLook(esm, look).c_str());
        for (int fg = 0; fg < 2; ++fg) {
            ActorBuilder ab(esm, gd);
            ab.setFaceGen(fg != 0);
            NifModel m;
            std::string key, why;
            float scale = 1;
            ActorRig rig;
            if (!ab.build(*r, m, key, scale, rig, &why)) { std::printf("  sin montar: %s\n", why.c_str()); continue; }
            std::printf("  %s: %zu formas, textura de la cara: %s\n", fg ? "con FaceGen" : "por defecto", m.shapes.size(),
                        fg ? (ab.lastFaceSource().empty() ? "(ninguna)" : ab.lastFaceSource().c_str()) : "la de la raza");
        }
    }
    return 0;
}
