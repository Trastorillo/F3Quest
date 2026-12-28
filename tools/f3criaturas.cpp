// Órdenes de f3info para revisar la postura de las criaturas:
//   f3info criaturas <Data> [filtro] [--todo]
//       Por cada carpeta de criatura, cuánto se inclina el tronco en cada animación que usa el combate (creatureSet)
//       respecto al esqueleto en reposo: una criatura "de pie" cuando debe ir a cuatro patas sale aquí como un ángulo
//       grande. Solo enseña las inclinadas más de 35°, o todas con --todo.
//   f3info criaturas <Data> [filtro] --hoja <salida.png>
//       Lámina con cada criatura en reposo y, al lado, andando (o atacando). Con --persona <ruta.kf> (varias veces),
//       una persona con cada una de esas animaciones.
//   f3info criaturas <Data> --llamas <salida> <EDID>...
//       Las criaturas que se digan, en fila y con lo que se mueve solo en ellas (la llama de los propulsores, vista por
//       SceneFx como en las gafas), desde cuatro lados y en dos momentos: <salida>_<giro>_<momento>.png. Lee también los DLC.
//   f3info criaturas <Data> --cabeza <salida> [filtro]...
//       Las piezas rígidas (ojos, sobre todo) de cada criatura distinta: de qué nodo cuelgan, con qué giro, y si quedan pegadas a
//       la piel de al lado (distancia, y si miran hacia el mismo sitio). Con filtro, su cabeza de cerca desde cinco ángulos:
//       <salida>_<EDID>.png.
//   f3info criaturas <Data> --armadas [filtro]
//       Las criaturas que llevan armas (con los DLC): carpeta, cada arma con su tipo de animación, si va incrustada y en qué
//       nodo, si tienen munición, y las animaciones que carga creatureSet para la que les toca.
//   f3info criaturas <Data> --pistas <carpeta> <kf>...
//       Prioridad de cada hueso en esas animaciones, cuánto se desplaza la raíz y sus marcas; y los nodos de arma del esqueleto.
//   f3info criaturas <Data> --ejes
//       En qué orden se componen los giros por ejes de los .kf, comparado con el reposo del esqueleto. Con --todo, cada fichero.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/dds.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "data/nif_fx.h"
#include "preview.h"
#include "world/actor.h"
#include "world/combat_anim.h"
#include "world/fx.h"
#include "world/inventory.h"
#include "world/weapon.h"

using namespace f3;

bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);  // f3info.cpp

// Orden en que se componen los giros por ejes (X, Y, Z) de las pistas: muchas empiezan con el hueso como está en el
// esqueleto, así que el orden bueno es el que más veces reproduce el giro de reposo con las primeras claves.
static int axisOrder(const std::string& dir, bool list) {
    BsaArchive bsa;
    std::string err;
    if (!bsa.open(dir + "/Fallout - Meshes.bsa", &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    const int orders[6][3] = {{0, 1, 2}, {0, 2, 1}, {1, 0, 2}, {1, 2, 0}, {2, 0, 1}, {2, 1, 0}};
    size_t good[6] = {}, n = 0, files = 0, people = 0;
    std::map<std::string, NifModel> skeletons;  // por carpeta
    auto skeletonFor = [&](std::string folder) -> const NifModel* {
        for (;;) {
            size_t sl = folder.find_last_of('\\');
            if (sl == std::string::npos) return nullptr;
            folder.resize(sl);
            auto it = skeletons.find(folder);
            if (it == skeletons.end()) {
                it = skeletons.emplace(folder, NifModel()).first;
                std::vector<uint8_t> b;
                if (const auto* e = bsa.find(folder + "\\skeleton.nif"))
                    if (bsa.read(*e, b)) loadNif(b.data(), b.size(), it->second, nullptr);
            }
            if (!it->second.nodes.empty()) return &it->second;
        }
    };
    double sum[6] = {};
    for (const auto& e : bsa.entries()) {
        const std::string& path = e.path;
        if (path.size() < 3 || path.compare(path.size() - 3, 3, ".kf") != 0) continue;
        std::vector<uint8_t> buf;
        KfAnim a;
        if (!bsa.read(e, buf) || !loadKf(buf.data(), buf.size(), a)) continue;
        bool any = false;
        float before = 0, after = 0;  // lo que más se aparta un hueso del reposo con el orden XYZ y con el ZYX
        const NifModel* sk = skeletonFor(path);
        for (const KfTrack& t : a.tracks) {
            if (t.eTime[0].empty() || t.eTime[1].empty() || t.eTime[2].empty()) continue;
            any = true;
            const int bone = sk ? sk->findNode(t.node) : -1;
            if (bone < 0) continue;
            const float* m = sk->nodes[size_t(bone)].local.r;
            const float v[3] = {t.eVal[0][0], t.eVal[1][0], t.eVal[2][0]};
            int turned = 0;
            for (float x : v) turned += std::fabs(std::sin(x)) > 0.1f || std::cos(x) < 0;
            if (turned < 2) continue;  // con un solo eje da igual el orden
            ++n;
            for (int o = 0; o < 6; ++o) {
                float q[4] = {1, 0, 0, 0};
                for (int ax : orders[o]) {
                    float c = std::cos(v[ax] / 2), sn = std::sin(v[ax] / 2);
                    float b[4] = {c, ax == 0 ? sn : 0, ax == 1 ? sn : 0, ax == 2 ? sn : 0};
                    float r[4] = {q[0] * b[0] - q[1] * b[1] - q[2] * b[2] - q[3] * b[3],
                                  q[0] * b[1] + q[1] * b[0] + q[2] * b[3] - q[3] * b[2],
                                  q[0] * b[2] - q[1] * b[3] + q[2] * b[0] + q[3] * b[1],
                                  q[0] * b[3] + q[1] * b[2] - q[2] * b[1] + q[3] * b[0]};
                    std::memcpy(q, r, sizeof(q));
                }
                // Ángulo entre los dos giros: por la traza de R(q) por la traspuesta del reposo
                const float w = q[0], x = q[1], y = q[2], z = q[3];
                const float R[9] = {1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y),
                                    2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x),
                                    2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)};
                float tr = 0;
                for (int k = 0; k < 9; ++k) tr += R[k] * m[k];
                float ang = std::acos(std::clamp((tr - 1) / 2, -1.0f, 1.0f)) * 57.29578f;
                sum[o] += ang;
                if (o == 0) before = std::max(before, ang);
                if (o == 5) after = std::max(after, ang);
                good[o] += ang < 3;
            }
        }
        files += any;
        if (list && before + after > 0) std::printf("%4.0f° %4.0f°  %s\n", before, after, path.c_str());
        people += any && path.find("characters\\") != std::string::npos;
    }
    std::printf("%zu animaciones con giro por ejes (%zu de personas); %zu pistas que comparar\n", files, people, n);
    for (int o = 0; o < 6; ++o)
        std::printf("  R%c*R%c*R%c: %zu coinciden (menos de 3°), diferencia media %.1f°\n", "xyz"[orders[o][0]],
                    "xyz"[orders[o][1]], "xyz"[orders[o][2]], good[o], n ? sum[o] / double(n) : 0.0);
    return 0;
}

static int flames(const std::string& dir, const std::string& out, char** ids, int n) {
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!loadGame(esm, dir, &err) || !openGameData(esm, dir, gd, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    ActorBuilder ab(esm, gd);
    std::vector<Image> images;
    int bad = 0;
    constexpr float kApart = 170;
    for (int side = 0; side < 4; ++side)
        for (int moment = 0; moment < 2; ++moment) {
            CellScene sc;
            std::vector<std::vector<NifXform>> worlds;
            for (int i = 0; i < n; ++i) {
                const Record* r = esm.byEditorId(ids[i]);
                NifModel m;
                std::string key, why;
                float scale = 1;
                ActorRig rig;
                if (!r || !ab.buildCreature(*r, m, key, scale, rig, &why)) { std::printf("%s: no sale %s\n", ids[i], why.c_str()); ++bad; continue; }
                std::vector<NifXform> world, pal;
                rigWorld(rig, 1.0f + float(moment) * 0.3f, world);
                std::vector<int> st;
                for (NifShape& sh : m.shapes) {
                    skinPalette(sh.skin, world, pal);
                    for (size_t v = 0; v * 3 + 2 < sh.rawPositions.size() && v * 4 + 3 < sh.skin.vBone.size(); ++v) {
                        float o[3] = {0, 0, 0}, q[3];
                        for (size_t k = 0; k < 4; ++k) {
                            const float g = sh.skin.vWeight[v * 4 + k];
                            const size_t b = sh.skin.vBone[v * 4 + k];
                            if (g <= 0 || b >= pal.size()) continue;
                            pal[b].apply(&sh.rawPositions[v * 3], q);
                            for (int c = 0; c < 3; ++c) o[c] += g * q[c];
                        }
                        std::memcpy(&sh.positions[v * 3], o, sizeof(o));
                    }
                    int t = -1;
                    if (!sh.diffuse.empty()) {
                        std::string path = BsaArchive::normalize(sh.diffuse);
                        if (path.rfind("textures\\", 0) != 0) path = "textures\\" + path;
                        t = int(std::find(sc.textures.begin(), sc.textures.end(), path) - sc.textures.begin());
                        if (t == int(sc.textures.size())) sc.textures.push_back(path);
                    }
                    st.push_back(t);
                }
                if (side == 0 && moment == 0)
                    std::printf("%s: %zu formas, %zu nodos que se mueven, %zu formas que cambian\n", ids[i], m.shapes.size(),
                                m.fx ? m.fx->nodes.size() : size_t(0), m.fx ? m.fx->shapes.size() : size_t(0));
                Placement p{};
                p.model = int(sc.models.size());
                p.actor = true;
                // Cada una gira sobre sí misma; la cámara no se mueve
                const float a = float(side) * 1.5707963f, c = std::cos(a) * scale, s = std::sin(a) * scale;
                const float x = (float(i) - float(n - 1) / 2) * kApart;
                const float pm[16] = {c, s, 0, 0, -s, c, 0, 0, 0, 0, scale, 0, x, 0, 0, 1};
                std::memcpy(p.m, pm, sizeof(pm));
                p.center[0] = x, p.center[2] = 60, p.radius = 120;
                sc.models.push_back(std::move(m));
                sc.shapeTexture.push_back(std::move(st));
                sc.fxTexture.emplace_back();
                sc.modelRig.push_back(-1);
                sc.placements.push_back(p);
                worlds.push_back(std::move(world));
            }
            if (images.empty()) {
                images.resize(sc.textures.size());
                std::vector<uint8_t> buf;
                for (size_t i = 0; i < images.size(); ++i)
                    if (gd.read(sc.textures[i], buf)) decodeDds(buf.data(), buf.size(), images[i], 512);
            }
            PreviewCamera cam{};
            cam.pos[1] = -float(n) * kApart * 0.62f - 60, cam.pos[2] = 130;
            cam.fovDeg = 80, cam.exposure = 1, cam.emissiveMult = 1;
            SceneFx fx;
            FxFrame frame;
            for (size_t i = 0; i < worlds.size(); ++i) fx.setBones(sc, int(i), worlds[i]);
            simulateFx(sc, cam, 1.0 + moment * 0.15, &esm, 12, fx, frame);
            const PreviewFx pfx{&fx, &frame};
            setPreviewFx(&pfx);
            const std::string file = out + "_" + std::to_string(side * 90) + "_" + std::to_string(moment) + ".png";
            if (!renderPreview(sc, images, cam, 1600, 520, file)) ++bad;
            setPreviewFx(nullptr);
        }
    return bad ? 1 : 0;
}

// Las formas de una criatura con los huesos en world
static void poseShapes(NifModel& m, const std::vector<NifXform>& world) {
    std::vector<NifXform> pal;
    for (NifShape& sh : m.shapes) {
        skinPalette(sh.skin, world, pal);
        const bool nr = sh.rawNormals.size() == sh.rawPositions.size() && sh.normals.size() == sh.positions.size();
        for (size_t v = 0; v * 3 + 2 < sh.rawPositions.size() && v * 4 + 3 < sh.skin.vBone.size(); ++v) {
            float o[3] = {0, 0, 0}, n[3] = {0, 0, 0}, q[3];
            for (size_t k = 0; k < 4; ++k) {
                const float g = sh.skin.vWeight[v * 4 + k];
                const size_t b = sh.skin.vBone[v * 4 + k];
                if (g <= 0 || b >= pal.size()) continue;
                pal[b].apply(&sh.rawPositions[v * 3], q);
                for (int c = 0; c < 3; ++c) o[c] += g * q[c];
                if (!nr) continue;
                pal[b].applyDir(&sh.rawNormals[v * 3], q);
                for (int c = 0; c < 3; ++c) n[c] += g * q[c];
            }
            std::memcpy(&sh.positions[v * 3], o, sizeof(o));
            if (nr) std::memcpy(&sh.normals[v * 3], n, sizeof(n));
        }
    }
}

// Lo pegada que queda una pieza a la piel: distancia media a su vértice más cercano, y parecido de las normales (-1 a 1)
static void fit(const std::vector<float>& pos, const std::vector<float>& nrm, const NifModel& m, float& dist, float& along) {
    dist = along = 0;
    size_t n = 0;
    for (size_t v = 0; v + 2 < pos.size(); v += 3, ++n) {
        float best = 1e18f, dot = 0;
        for (const NifShape& sh : m.shapes) {
            if (sh.skin.bones.size() < 2) continue;
            for (size_t w = 0; w + 2 < sh.positions.size(); w += 3) {
                float d = 0;
                for (int k = 0; k < 3; ++k) d += (pos[v + k] - sh.positions[w + k]) * (pos[v + k] - sh.positions[w + k]);
                if (d >= best) continue;
                best = d, dot = 0;
                if (nrm.size() == pos.size() && sh.normals.size() == sh.positions.size())
                    for (int k = 0; k < 3; ++k) dot += nrm[v + k] * sh.normals[w + k];
            }
        }
        dist += std::sqrt(best), along += dot;
    }
    if (n) dist /= float(n), along /= float(n);
}

static int heads(const std::string& dir, const std::string& out, const std::vector<std::string>& filters) {
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!loadGame(esm, dir, &err) || !openGameData(esm, dir, gd, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    ActorBuilder ab(esm, gd);
    std::set<std::string> seen;
    int bad = 0;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("CREA")) continue;
        std::string id = esm.editorId(r), low = id;
        for (char& c : low) c = char(std::tolower(uint8_t(c)));
        bool want = filters.empty();
        for (std::string f : filters) {
            for (char& c : f) c = char(std::tolower(uint8_t(c)));
            want = want || low.find(f) != std::string::npos;
        }
        NifModel m;
        std::string key;
        float scale = 1;
        ActorRig rig;
        if (!want || !ab.buildCreature(r, m, key, scale, rig, nullptr) || !rig.skeleton || !seen.insert(key).second) continue;
        std::vector<NifXform> world;
        rigWorld(rig, 0, world);
        poseShapes(m, world);
        size_t at = key.find('|', 5);
        std::string folder = key.substr(5, at - 5);
        for (char& c : folder) if (c == '/') c = '\\';
        folder = "meshes\\" + folder.substr(0, folder.find_last_of('\\') + 1);
        std::printf("%s  %s\n", id.c_str(), key.c_str());
        while (at != std::string::npos) {
            const size_t end = key.find('|', at + 1);
            const std::string part = key.substr(at + 1, end == std::string::npos ? end : end - at - 1);
            at = end;
            std::vector<uint8_t> bytes;
            NifModel raw;
            if (!gd.read(folder + part, bytes) || !loadNif(bytes.data(), bytes.size(), raw, nullptr)) { std::printf("    %s: no se lee\n", part.c_str()); continue; }
            for (const NifShape& sh : raw.shapes) {
                if (sh.skinned) continue;
                std::printf("    %s \"%s\" %zu vértices, %s, sombreador %d %llx, mezcla %d recorte %d\n", part.c_str(), sh.name.c_str(),
                            sh.positions.size() / 3, sh.diffuse.c_str(), sh.shaderType, static_cast<unsigned long long>(sh.shaderFlags), sh.alphaBlend, sh.alphaTest);
                auto show = [](const char* what, const NifXform& x) {
                    std::printf("        %s giro (%.2f %.2f %.2f)(%.2f %.2f %.2f)(%.2f %.2f %.2f) en (%.1f %.1f %.1f) x%.2f\n", what, x.r[0], x.r[1],
                                x.r[2], x.r[3], x.r[4], x.r[5], x.r[6], x.r[7], x.r[8], x.t[0], x.t[1], x.t[2], x.s);
                };
                show("forma", sh.local);
                int bone = -1, node = -1;
                bool prn = false;
                for (int n = sh.parentNode; n >= 0; n = raw.nodes[size_t(n)].parent) {
                    const NifNode& nd = raw.nodes[size_t(n)];
                    show(("nodo \"" + nd.name + "\" prn \"" + nd.prn + "\"").c_str(), nd.local);
                    if (bone >= 0) continue;
                    // Como ActorBuilder::buildCreature: el dato "Prn" manda sobre el nombre
                    node = n;
                    if (!nd.prn.empty() && nd.prn != nd.name) bone = rig.skeleton->findNode(nd.prn);
                    prn = bone >= 0;
                    if (!prn) bone = rig.skeleton->findNode(nd.name);
                }
                if (bone < 0) { std::puts("        sin hueso"); continue; }
                const NifNode& nd = raw.nodes[size_t(node)];
                for (const NifShape& b : m.shapes)  // y dónde ha quedado de verdad en la criatura montada
                    if (b.skin.bones.size() == 1 && b.name == sh.name && b.rawPositions == sh.positions) {
                        float d, a;
                        fit(b.positions, b.normals, m, d, a);
                        std::printf("        en el juego, de \"%s\": a %.2f de la piel, normales %.2f\n", b.skin.bones[0].c_str(), d, a);
                        break;
                    }
                const NifXform own = nd.parent >= 0 ? raw.nodes[size_t(nd.parent)].world.inverse() : NifXform();
                NifXform placed = own;  // el sitio del nodo sin su giro
                std::copy(nd.local.t, nd.local.t + 3, placed.t);
                placed = placed * nd.world.inverse();
                const std::pair<const char*, NifXform> ways[] = {{"con su giro", own}, {"sin su transformación", nd.world.inverse()}, {"solo con su sitio", placed}};
                for (const auto& [name, way] : ways) {
                    const NifXform x = world[size_t(bone)] * way;
                    std::vector<float> p(sh.positions.size()), n(sh.normals.size());
                    for (size_t v = 0; v + 2 < p.size(); v += 3) x.apply(&sh.positions[v], &p[v]);
                    for (size_t v = 0; v + 2 < n.size(); v += 3) x.applyDir(&sh.normals[v], &n[v]);
                    float d, a;
                    fit(p, n, m, d, a);
                    std::printf("        %s%s: a %.2f de la piel, normales %.2f\n", name, prn ? " (prn)" : "", d, a);
                }
            }
        }
        const int head = rig.skeleton->findNode("Bip01 Head");
        if (filters.empty() || head < 0) continue;
        // Cinco veces la misma, girada, con la cabeza delante de la cámara
        CellScene sc;
        std::vector<int> st;
        for (const NifShape& sh : m.shapes) {
            int t = -1;
            if (!sh.diffuse.empty()) {
                std::string path = BsaArchive::normalize(sh.diffuse);
                if (path.rfind("textures\\", 0) != 0) path = "textures\\" + path;
                t = int(std::find(sc.textures.begin(), sc.textures.end(), path) - sc.textures.begin());
                if (t == int(sc.textures.size())) sc.textures.push_back(path);
            }
            st.push_back(t);
        }
        sc.models.push_back(m);
        sc.shapeTexture.push_back(st);
        sc.fxTexture.emplace_back();
        sc.modelRig.push_back(-1);
        const float* h = world[size_t(head)].t;
        constexpr float kStep = 45;
        for (int i = 0; i < 5; ++i) {
            const float a = 3.1415927f + float(i - 2) * 0.7853982f, c = std::cos(a), s = std::sin(a);
            Placement p{};
            p.model = 0, p.actor = true;
            const float x = float(i - 2) * kStep;
            const float pm[16] = {c, s, 0, 0, -s, c, 0, 0, 0, 0, 1, 0, x - (c * h[0] - s * h[1]), -(s * h[0] + c * h[1]), -h[2], 1};
            std::memcpy(p.m, pm, sizeof(pm));
            p.center[0] = x, p.radius = 200;
            sc.placements.push_back(p);
        }
        for (int k = 0; k < 3; ++k) sc.ambientG[k] = 0.75f, sc.directionalG[k] = 0.5f;
        sc.directionalDir[0] = 0.3f, sc.directionalDir[1] = -0.7f, sc.directionalDir[2] = 0.65f;
        std::vector<Image> images(sc.textures.size());
        for (size_t i = 0; i < images.size(); ++i) {
            std::vector<uint8_t> buf;
            if (gd.read(sc.textures[i], buf)) decodeDds(buf.data(), buf.size(), images[i], 1024);
            if (!images[i].width) std::printf("    sin textura %s\n", sc.textures[i].c_str());
        }
        PreviewCamera cam{};
        cam.fovDeg = 20, cam.exposure = 1, cam.emissiveMult = 1;
        cam.pos[1] = -2.5f * kStep / std::tan(10 * 3.14159265f / 180), cam.pos[2] = 2;
        if (!renderPreview(sc, images, cam, 2400, 520, out + "_" + id + ".png")) ++bad;
    }
    return bad ? 1 : 0;
}

// Lámina con todas las criaturas (o las personas con las animaciones que se digan) en fila, cada una con su pose
struct Sheet {
    CellScene scene;
    std::map<std::string, int> tex;
    int n = 0;
    static constexpr int kCols = 9;
    void add(const NifModel& model, const ActorRig& rig, const KfAnim& a, float t) {
        std::map<std::string, KfKey> pose;
        a.sample(t, pose);
        std::vector<NifXform> world, pal;
        PoseFix fix = rig.fix;
        poseSkeleton(*rig.skeleton, pose, world, &fix);
        NifModel m = model;
        float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
        std::vector<int> st;
        for (NifShape& sh : m.shapes) {
            if (sh.skinned && sh.rawPositions.size() == sh.positions.size()) {
                skinPalette(sh.skin, world, pal);
                for (size_t v = 0; v * 3 < sh.positions.size(); ++v) {
                    float p[3] = {0, 0, 0}, nr[3] = {0, 0, 0}, sum = 0;
                    for (int q = 0; q < 4; ++q) {
                        const float w = sh.skin.vWeight[v * 4 + size_t(q)];
                        if (w <= 0) continue;
                        const NifXform& b = pal[sh.skin.vBone[v * 4 + size_t(q)]];
                        float o[3];
                        b.apply(&sh.rawPositions[v * 3], o);
                        for (int k = 0; k < 3; ++k) p[k] += o[k] * w;
                        if (sh.rawNormals.size() == sh.positions.size()) {
                            b.applyDir(&sh.rawNormals[v * 3], o);
                            for (int k = 0; k < 3; ++k) nr[k] += o[k] * w;
                        }
                        sum += w;
                    }
                    for (int k = 0; k < 3 && sum > 0; ++k) sh.positions[v * 3 + size_t(k)] = p[k] / sum;
                    if (sh.normals.size() == sh.positions.size()) std::memcpy(&sh.normals[v * 3], nr, sizeof(nr));
                }
            }
            for (size_t i = 0; i < sh.positions.size(); ++i) {
                lo[i % 3] = std::min(lo[i % 3], sh.positions[i]);
                hi[i % 3] = std::max(hi[i % 3], sh.positions[i]);
            }
            if (!sh.glow.empty() && tex.try_emplace(sh.glow, int(scene.textures.size())).second) scene.textures.push_back(sh.glow);
            int ti = -1;
            if (!sh.diffuse.empty()) {
                std::string k = BsaArchive::normalize(sh.diffuse);
                if (k.rfind("textures\\", 0) != 0) k = "textures\\" + k;
                auto [it, fresh] = tex.try_emplace(k, int(scene.textures.size()));
                if (fresh) scene.textures.push_back(k);
                ti = it->second;
            }
            st.push_back(ti);
        }
        const float size = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2], 1.0f}), s = 85 / size;
        Placement p{};
        p.model = int(scene.models.size());
        // Girada 35° para verla de tres cuartos
        const float c = 0.819f * s, sn = 0.574f * s;
        const float cx = (lo[0] + hi[0]) / 2, cy = (lo[1] + hi[1]) / 2;
        const float m16[16] = {c, sn, 0, 0, -sn, c, 0, 0, 0, 0, s, 0,
                               float(n % kCols) * 100 - (c * cx - sn * cy), -(sn * cx + c * cy), float(-(n / kCols)) * 100 - s * lo[2], 1};
        std::memcpy(p.m, m16, sizeof(m16));
        ++n;
        scene.models.push_back(std::move(m));
        scene.modelKeys.emplace_back();
        scene.shapeTexture.push_back(std::move(st));
        scene.modelRig.push_back(-1);
        scene.placements.push_back(p);
    }
    bool write(const GameData& gd, const std::string& path) {
        for (int k = 0; k < 3; ++k) scene.ambientG[k] = 0.75f, scene.directionalG[k] = 0.5f;
        scene.directionalDir[0] = 0.3f, scene.directionalDir[1] = -0.7f, scene.directionalDir[2] = 0.65f;
        std::vector<Image> imgs(scene.textures.size());
        std::vector<uint8_t> b;
        for (size_t i = 0; i < imgs.size(); ++i)
            if (gd.read(scene.textures[i], b)) decodeDds(b.data(), b.size(), imgs[i], 256);
        const int rows = (n + kCols - 1) / kCols;
        PreviewCamera cam;
        cam.fovDeg = 20;
        const float dist = 50.0f * kCols / std::tan(10 * 3.14159265f / 180);
        cam.pos[0] = 50.0f * (kCols - 1), cam.pos[1] = -dist, cam.pos[2] = 50 - 50.0f * float(rows - 1);
        return renderPreview(scene, imgs, cam, 1800, 200 * rows, path);
    }
};

static int armed(const std::string& dir, const std::string& filter) {
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!loadGame(esm, dir, &err) || !openGameData(esm, dir, gd, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    ItemDb items(esm);
    std::map<std::string, std::vector<std::string>> groups;
    // En qué interiores hay cada una
    std::map<uint32_t, std::set<std::string>> rooms;
    for (const Record& r : esm.records())
        if (r.type == fourcc("CELL"))
            if (const std::string id = esm.editorId(r); !id.empty())
                for (const Record* c : esm.cellChildren(r)) {
                    if (c->type != fourcc("ACRE")) continue;
                    std::vector<SubRecord> subs;
                    std::vector<uint8_t> scratch;
                    if (esm.subRecords(*c, subs, scratch))
                        for (const SubRecord& s : subs)
                            if (s.type == fourcc("NAME") && s.size >= 4) rooms[s.data[0] | s.data[1] << 8 | s.data[2] << 16 | uint32_t(s.data[3]) << 24].insert(id);
                }
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("CREA")) continue;
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        std::string own, kffz, znam;
        uint32_t flags = 0;
        if (!esm.subRecords(r, subs, scratch)) continue;
        for (const SubRecord& s : subs) {
            const auto text = [&] { return std::string(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size)); };
            if (s.type == fourcc("MODL")) own = text();
            if (s.type == fourcc("ACBS") && s.size >= 4) flags = s.data[0] | s.data[1] << 8 | s.data[2] << 16 | uint32_t(s.data[3]) << 24;
            if (s.type == fourcc("KFFZ")) for (uint32_t i = 0; i < s.size; ++i) kffz += s.data[i] ? char(s.data[i]) : ' ';
            if (s.type == fourcc("ZNAM") && s.size >= 4) if (const Record* z = esm.byFormId(s.data[0] | s.data[1] << 8 | s.data[2] << 16 | uint32_t(s.data[3]) << 24)) znam = esm.editorId(*z);
        }
        std::string line = own + " |";
        bool any = false;
        const auto carried = items.contents(r.formId, 10);
        for (const auto& [form, n] : carried) {
            WeaponStats w;
            const Record* it = esm.byFormId(form);
            if (!it || it->type != fourcc("WEAP") || !readWeapon(esm, form, w)) continue;
            any = true;
            bool ammo = !w.usesAmmo();
            const auto list = items.formList(w.ammo);
            for (const auto& c : carried) ammo = ammo || c.first == w.ammo || std::find(list.begin(), list.end(), c.first) != list.end();
            char b[320];
            std::snprintf(b, sizeof b, " %s{%s%u f1=%02x f2=%x nodo=%s daño=%d carg=%d alc=%.0f %s%s}", w.edid.c_str(), weaponAnimPrefix(int(w.anim)), w.anim, w.flags1, w.flags2, w.node.c_str(), w.damage,
                          w.clipSize, w.maxRange, w.model.c_str(), ammo ? "" : " SIN MUNICIÓN");
            line += b;
        }
        if (!any) continue;
        const std::string id = esm.editorId(r);
        if (!filter.empty() && line.find(filter) == std::string::npos && id.find(filter) == std::string::npos) continue;
        groups[line + " | kf: " + kffz + "| estilo " + znam + (flags & 0x800000 ? " INMÓVIL" : "")].push_back(id);
        if (const auto at = rooms.find(r.formId); at != rooms.end()) {
            groups[line + " | kf: " + kffz + "| estilo " + znam + (flags & 0x800000 ? " INMÓVIL" : "")].back() += " (" + *at->second.begin() + (at->second.size() > 1 ? "," + *at->second.rbegin() : "") + ")";
        }
    }
    for (const auto& [k, v] : groups) {
        std::printf("%zu x %s\n    ", v.size(), k.c_str());
        for (size_t i = 0; i < v.size() && i < 6; ++i) std::printf("%s ", v[i].c_str());
        std::printf("\n");
    }
    return 0;
}

static int tracks(const std::string& dir, const std::string& folder, char** names, int n) {
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!loadGame(esm, dir, &err) || !openGameData(esm, dir, gd, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    std::vector<uint8_t> b;
    NifModel sk;
    if (gd.read(folder + "skeleton.nif", b) && loadNif(b.data(), b.size(), sk, nullptr))
        for (const NifNode& x : sk.nodes)
            if (x.name.find("Weapon") != std::string::npos || x.name.find("Projectile") != std::string::npos || x.name.find("Spine") != std::string::npos)
                std::printf("nodo %s (de %s)\n", x.name.c_str(), x.parent >= 0 ? sk.nodes[size_t(x.parent)].name.c_str() : "-");
    CombatAnimLibrary lib(gd);
    for (int i = 0; i < n; ++i) {
        const auto a = lib.load(folder + names[i]);
        if (!a) { std::printf("%s: no está\n", names[i]); continue; }
        std::map<std::string, KfKey> k0, k1;
        a->sample(0, k0), a->sample(a->duration, k1);
        std::printf("%s %.2f s\n   ", names[i], a->duration);
        for (const auto& [node, k] : k0) std::printf(" %s:%d", node.c_str(), k.prio);
        std::printf("\n");
        for (const char* root : {"bip01", "bip01 nonaccum"})
            if (k0.count(root) && k0[root].hasT)
                std::printf("    %s (%.0f %.0f %.0f) -> (%.0f %.0f %.0f)\n", root, k0[root].t[0], k0[root].t[1], k0[root].t[2], k1[root].t[0], k1[root].t[1], k1[root].t[2]);
        for (const float at : {0.0f, a->duration})
            if (NifXform x; weaponTrack(*a, at, x)) std::printf("    el arma a los %.2f s: (%.1f %.1f %.1f)\n", at, x.t[0], x.t[1], x.t[2]);
        for (const auto& [t, m] : a->textKeys) std::printf("    %.2f %s\n", t, m.c_str());
    }
    return 0;
}

int creatureCommand(const std::string& cmd, int argc, char** argv) {
    if (cmd != "criaturas") return -1;
    const std::string dir = argv[2];
    if (argc > 5 && std::string(argv[3]) == "--pistas") return tracks(dir, argv[4], argv + 5, argc - 5);
    if (argc > 3 && std::string(argv[3]) == "--armadas") return armed(dir, argc > 4 ? argv[4] : "");
    if (argc > 3 && std::string(argv[3]) == "--ejes") return axisOrder(dir, argc > 4 && std::string(argv[4]) == "--todo");
    std::string filter, sheetPath;
    std::vector<std::string> human;
    bool everything = false;
    for (int i = 3; i < argc; ++i) {
        if (std::string(argv[i]) == "--todo") everything = true;
        else if (std::string(argv[i]) == "--hoja" && i + 1 < argc) sheetPath = argv[++i];
        else if (std::string(argv[i]) == "--persona" && i + 1 < argc) human.push_back(argv[++i]);
        else filter = argv[i];
    }
    if (argc > 5 && std::string(argv[3]) == "--llamas") return flames(dir, argv[4], argv + 5, argc - 5);
    if (argc > 4 && std::string(argv[3]) == "--cabeza") return heads(dir, argv[4], std::vector<std::string>(argv + 5, argv + argc));
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!esm.load(dir + "/Fallout3.esm", &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    for (const char* name : {"/Fallout - Meshes.bsa", "/Fallout - Textures.bsa"}) {
        auto bsa = std::make_unique<BsaArchive>();
        if (!bsa->open(dir + name, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        gd.addArchive(std::move(bsa));
    }

    ActorBuilder ab(esm, gd);
    CombatAnimLibrary lib(gd);
    Sheet sheet;
    if (!human.empty()) {
        // --persona kf...: el sheriff de Megaton con cada animación (a un tercio), en la lámina
        const Record* npc = esm.byEditorId("LucasSimms");
        NifModel m;
        std::string key;
        float scale = 1;
        ActorRig rig;
        if (!npc || !ab.build(*npc, m, key, scale, rig, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        for (const std::string& h : human) {
            auto a = lib.load(BsaArchive::normalize(h));
            std::printf("  %d: %s%s\n", sheet.n, h.c_str(), a ? "" : " (no está)");
            if (a) sheet.add(m, rig, *a, a->duration / 3);
        }
        return sheet.write(gd, sheetPath) ? 0 : 1;
    }
    std::set<std::string> seen;
    int bad = 0, clips = 0;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("CREA")) continue;
        NifModel m;
        std::string key;
        float scale = 1;
        ActorRig rig;
        if (!ab.buildCreature(r, m, key, scale, rig, nullptr) || !rig.skeleton) continue;
        // key: "crea|carpeta\skeleton.nif|piezas"
        std::string folder = key.substr(5, key.find('|', 5) - 5);
        folder = "meshes\\" + folder.substr(0, folder.find_last_of('\\') + 1);
        if (!filter.empty() && folder.find(filter) == std::string::npos) continue;
        if (!seen.insert(folder).second) continue;
        auto set = lib.creatureSet(folder, rig.anim);
        std::printf("%s (%s) reposo: %s\n", folder.c_str(), esm.editorId(r).c_str(), rig.anim ? "sí" : "no");
        if (!sheetPath.empty()) {
            // Reposo, y al lado el primer ataque (o lo que haya) a la mitad
            if (set->idle) sheet.add(m, rig, *set->idle, 0);
            const auto& act = set->walk ? set->walk : !set->attacks.empty() ? set->attacks[0] : set->aim;
            if (act) sheet.add(m, rig, *act, act->duration / 2);
            std::printf("    en la lámina hasta la %d\n", sheet.n - 1);
        }
        const NifModel& sk = *rig.skeleton;
        {
            // Lo más bajo del modelo en reposo sobre el punto donde está puesta (0: apoyada; las que vuelan, más)
            float low = 1e9f;
            for (const NifShape& sh : m.shapes)
                for (size_t i = 2; i < sh.positions.size(); i += 3) low = std::min(low, sh.positions[i]);
            std::printf("    lo más bajo a %.0f (pies: %s)\n", low * scale, sk.findNode("Bip01 L Foot") >= 0 ? "sí" : "no");
        }
        const int hip = std::max(sk.findNode("Bip01 Pelvis"), sk.findNode("Bip01 NonAccum"));
        const int root = sk.findNode("Bip01"), acc = sk.findNode("Bip01 NonAccum");
        for (int n : {root, acc, sk.findNode("Bip01 Pelvis"), sk.findNode("Bip01 Spine")})
            if (everything && n >= 0) {
                const NifXform& l = sk.nodes[size_t(n)].local;
                std::printf("    %-15s local: filas (%.2f %.2f %.2f)(%.2f %.2f %.2f)(%.2f %.2f %.2f) t (%.0f %.0f %.0f)\n",
                            sk.nodes[size_t(n)].name.c_str(), l.r[0], l.r[1], l.r[2], l.r[3], l.r[4], l.r[5], l.r[6], l.r[7],
                            l.r[8], l.t[0], l.t[1], l.t[2]);
            }
        if (hip < 0) { std::puts("    sin cadera"); continue; }
        auto check = [&](const char* what, const std::shared_ptr<const KfAnim>& a) {
            if (!a) return;
            ++clips;
            CombatAnimState st;
            st.play(a, 1, true, 1, 0);
            float worst = 0, height = 0;
            for (int i = 0; i < 5; ++i) {
                st.t = a->duration * float(i) / 5.0f;
                std::vector<NifXform> w;
                combatPose(rig, st, w);
                // Lo que se inclina la cadera respecto al reposo, sin contar el giro sobre la vertical: el "arriba"
                // del reposo, llevado con el hueso
                const NifXform& a0 = sk.nodes[size_t(hip)].world;
                const NifXform& a1 = w[size_t(hip)];
                float z = 0;
                for (int k = 0; k < 3; ++k) z += a1.r[6 + k] * a0.r[6 + k];
                float ang = std::acos(std::clamp(z, -1.0f, 1.0f)) * 57.29578f;
                worst = std::max(worst, ang);
                height = std::max(height, a1.t[2]);
            }
            if (worst > 35) ++bad;
            if (worst <= 35 && !everything) return;
            std::printf("    %-10s %5.0f°  cadera a %4.0f (reposo %4.0f)  %s\n", what, worst, height,
                        sk.nodes[size_t(hip)].world.t[2], lib.nameOf(a.get()).c_str());
            if (everything)
                for (const KfTrack& t : a->tracks)
                    if (t.node == "bip01" || t.node == "bip01 nonaccum" || t.node == "bip01 pelvis" || t.node == "bip01 spine") {
                        std::map<std::string, KfKey> k;
                        a->sample(0, k);
                        const KfKey& q = k[t.node];
                        std::printf("        %-15s giro %d (%.2f %.2f %.2f %.2f) pos %d (%.0f %.0f %.0f) prio %d; claves giro %zu, ejes %zu/%zu/%zu, spline %d/%zu/%zu\n", t.node.c_str(),
                                    q.hasR, q.q[0], q.q[1], q.q[2], q.q[3], q.hasT, q.t[0], q.t[1], q.t[2], q.prio,
                                    t.rTime.size(), t.eTime[0].size(), t.eTime[1].size(), t.eTime[2].size(), t.nCp, t.cT.size(), t.cR.size());
                    }
        };
        check("reposo", set->idle);
        check("alerta", set->aim);
        check("andar", set->walk);
        check("correr", set->run);
        check("izquierda", set->left);
        check("derecha", set->right);
        check("atrás", set->back);
        check("girar izq", set->turnLeft);
        check("girar der", set->turnRight);
        check("golpe", set->hit);
        for (const auto& a : set->attacks) check("ataque", a);
        for (const auto& a : set->deaths) check("muerte", a);
    }
    if (!sheetPath.empty() && !sheet.write(gd, sheetPath)) std::fprintf(stderr, "no se pudo escribir la lámina\n");
    std::printf("%zu carpetas, %d animaciones, %d inclinadas más de 35°\n", seen.size(), clips, bad);
    return 0;
}
