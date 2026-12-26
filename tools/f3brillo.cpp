// f3info brillo <Data> <trozo de la ruta>...: con qué brilla y qué refleja cada forma de los modelos que lo llevan en su nombre
// f3info brillo <Data> <trozo> <salida.png> [viejo]: una foto del primero, bajo una lámpara. viejo: sin reflejos, y con los
// relieves sin alfa brillando enteros
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>

#include "data/dds.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "preview.h"
#include "world/cell.h"
#include "data/nif.h"

using namespace f3;
bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);

static int photo(const GameData& gd, const std::string& part, const std::string& out, bool old) {
    std::vector<uint8_t> b;
    for (const std::string& path : gd.list("meshes\\", ".nif")) {
        NifModel m;
        if (path.find(part) == std::string::npos || !gd.read(path, b) || !loadNif(b.data(), b.size(), m) || m.shapes.empty()) continue;
        CellScene sc;
        std::vector<int> st;
        float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
        for (const NifShape& s : m.shapes) {
            addMapTextures(sc.textures, s);
            auto it = std::find(sc.textures.begin(), sc.textures.end(), s.diffuse);
            st.push_back(s.diffuse.empty() ? -1 : int(it - sc.textures.begin()));
            if (!s.diffuse.empty() && it == sc.textures.end()) sc.textures.push_back(s.diffuse);
            for (size_t i = 0; i < s.positions.size(); ++i) lo[i % 3] = std::min(lo[i % 3], s.positions[i]), hi[i % 3] = std::max(hi[i % 3], s.positions[i]);
        }
        float size = 0;
        for (int k = 0; k < 3; ++k) size = std::max(size, hi[k] - lo[k]);
        std::vector<Image> images(sc.textures.size());
        for (size_t i = 0; i < images.size(); ++i)
            if (gd.read(sc.textures[i], b) && decodeSceneTexture(sc.textures[i], b, images[i], 1024) && old && images[i].noAlpha)
                for (size_t a = 3; a < images[i].rgba.size(); a += 4) images[i].rgba[a] = 255;
        Placement p;
        const float id[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        std::memcpy(p.m, id, sizeof id);
        for (int k = 0; k < 3; ++k) p.center[k] = (lo[k] + hi[k]) / 2, sc.ambientG[k] = 0.3f;
        p.model = 0, p.radius = size;
        PointLight L{};
        L.pos[0] = p.center[0] - size * 0.7f, L.pos[1] = p.center[1] - size, L.pos[2] = hi[2] + size * 0.6f, L.radius = size * 4;
        for (int k = 0; k < 3; ++k) L.colorG[k] = 0.8f, L.color[k] = 0.6f;
        sc.lights.push_back(L);
        p.lightCount = 1, p.lights[0] = 0;
        sc.models.push_back(std::move(m)), sc.shapeTexture.push_back(std::move(st)), sc.fxTexture.emplace_back(), sc.modelRig.push_back(-1), sc.placements.push_back(p);
        PreviewMirrors mirrors;
        mirrors.load(gd, sc.models);
        setPreviewMirrors(old ? nullptr : &mirrors);
        PreviewCamera cam{};
        cam.heading = -0.5f, cam.pitch = -0.2f, cam.fovDeg = 60, cam.exposure = cam.emissiveMult = 1;
        const float away = size * 1.25f;
        cam.pos[0] = p.center[0] + std::sin(0.5f) * away, cam.pos[1] = p.center[1] - std::cos(0.5f) * away, cam.pos[2] = p.center[2] + away * 0.2f;
        const bool ok = renderPreview(sc, images, cam, 900, 700, out);
        setPreviewMirrors(nullptr);
        std::printf("%s\n", path.c_str());
        return ok ? 0 : 1;
    }
    return 1;
}

int brilloCommand(int argc, char** argv) {
    if (argc < 4) return 2;
    std::string err;
    EsmFile esm;
    GameData gd;
    if (!loadGame(esm, argv[2], &err) || !openGameData(esm, argv[2], gd, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    nifRelief = true;
    if (const std::string out = argc > 4 ? argv[4] : ""; out.size() > 4 && out.compare(out.size() - 4, 4, ".png") == 0) return photo(gd, argv[3], out, argc > 5);
    std::vector<uint8_t> b;
    std::map<std::string, std::string> alphas;
    auto alpha = [&](const std::string& path) -> const std::string& {
        std::string& a = alphas[path];
        Image im;
        if (!a.empty()) return a;
        if (path.empty() || !gd.read(path, b) || !decodeDds(b.data(), b.size(), im, 128)) return a = "no está";
        double sum[4] = {};
        const size_t n = size_t(im.width) * size_t(im.height);
        for (size_t i = 0; i < n; ++i) for (int k = 0; k < 4; ++k) sum[k] += im.rgba[i * 4 + size_t(k)];
        char s[96];
        std::snprintf(s, sizeof s, "rgb %.2f %.2f %.2f alfa %.2f", sum[0] / 255 / double(n), sum[1] / 255 / double(n), sum[2] / 255 / double(n), sum[3] / 255 / double(n));
        return a = s;
    };
    for (const std::string& path : gd.list("meshes\\", ".nif")) {
        bool ours = false;
        for (int i = 3; i < argc; ++i) ours = ours || path.find(argv[i]) != std::string::npos;
        NifModel m;
        if (!ours || !gd.read(path, b) || !loadNif(b.data(), b.size(), m)) continue;
        std::printf("%s\n", path.c_str());
        for (const NifShape& s : m.shapes)
            if (!s.unlit) std::printf("   %-22.22s flags %08x tipo %d exp %.0f | %s (%s) | refleja %.2f %s [%s]\n", s.name.c_str(), unsigned(s.shaderFlags), s.shaderType,
                        s.gloss, s.relief.c_str(), alpha(s.relief).c_str(), s.mirrorScale, s.mirror.c_str(), s.mirrorMask.c_str());
    }
    return 0;
}
