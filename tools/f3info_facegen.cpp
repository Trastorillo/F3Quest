// Órdenes de f3info para FaceGen (caras).
//   f3info facegen <Data> <NPC_ EditorID>...   monta cada NPC con y sin FaceGen y dice de dónde sale la textura
#include <cstdio>
#include <memory>
#include <string>

#include "data/bsa.h"
#include "data/esm.h"
#include "world/actor.h"
#include "world/cell.h"
#include "world/facegen.h"

using namespace f3;

int faceCommand(const std::string& cmd, int argc, char** argv) {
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
