// Órdenes de f3info para los efectos (partículas, haces, texturas que se mueven, golpes y truenos):
//   f3info efectos <Data> viento         el viento arrastra las partículas de los modelos que le hacen caso
//   f3info efectos <Data> datos          valores que traen los sistemas de partículas y las superficies sin luz (histogramas)
//   f3info efectos <Data> nif <ruta>...   lo que se ha leído de un modelo
//   f3info efectos <Data> orientacion    el polvo corre a lo largo de su lámina y las llamas quedan de pie, desde varios sitios
//   f3info efectos <Data> opacidad       formas casi opacas sin mezcla en el fichero, y formas sin luz con color propio
//   f3info efectos <Data> brillos        luz propia de las formas: con mapa de brillo y sin él
//   f3info efectos <Data> texturas <mundo> <x> <y>...  lo que ocupan en la GPU las de los objetos de fuera, normales y altas, y lo
//       que hay que pintar, con 2 y con 3 celdas alrededor
//   f3info efectos <Data> memoria <celda>...  lo que ocupan en la GPU las texturas de una celda interior y sus mapas de brillo
//   f3info efectos <Data> inventario     tipos de bloque de efectos: en cuántos nif salen, en todo el juego y en Megatón
#include <array>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "data/bsa.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "data/nif.h"
#include "data/nif_fx.h"
#include "world/cell.h"
#include "world/exterior.h"
#include "world/game_options.h"
#include "world/fx.h"
#include "world/fx_burst.h"

using namespace f3;

namespace {

bool openAll(const std::string& dir, EsmFile& esm, GameData& gd, std::vector<std::string>* archives = nullptr) {
    std::string err;
    if (!esm.load(dir + "/Fallout3.esm", &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return false; }
    for (const char* dlc : {"Anchorage.esm", "ThePitt.esm", "BrokenSteel.esm", "PointLookout.esm", "Zeta.esm"})
        if (!esm.addPlugin(dir + "/" + dlc, &err)) std::fprintf(stderr, "aviso: %s\n", err.c_str());
    for (const std::string& pl : esm.plugins())
        for (const std::string& n : pluginArchives(pl)) {
            auto a = std::make_unique<BsaArchive>();
            if (!a->open(dir + "/" + n, &err)) { std::fprintf(stderr, "aviso: %s\n", err.c_str()); continue; }
            if (archives) archives->push_back(dir + "/" + n);
            gd.addArchive(std::move(a));
        }
    return true;
}

// Tipos que interesan (los de geometría, colisión y piel son de siempre)
bool effectType(const std::string& t) {
    for (const char* p : {"NiPSys", "NiParticle", "BSPSys", "BSStrip", "BSMaster", "BSParent", "NiBillboard", "BSShaderNoLighting",
                          "NiAlphaController", "NiVis", "NiUV", "NiMaterialColor", "NiTextureTransform", "NiFlip", "BSMaterial",
                          "BSRefraction", "BSFrustum", "NiFloatExtraDataController", "NiControllerManager", "TileShader",
                          "SkyShader", "WaterShader", "Lighting30", "BSWind", "BSMultiBound", "BSProcLightning", "BSDecal",
                          "NiLight", "NiPoint", "BSBlast", "BSDamage", "BSDebris", "NiMesh", "NiPlanar", "NiSpherical"})
        if (t.compare(0, std::strlen(p), p) == 0) return true;
    return false;
}

int inventory(const std::string& dir) {
    EsmFile esm;
    GameData gd;
    if (!openAll(dir, esm, gd)) return 1;

    // Modelos de Megatón: sus celdas del mundo y sus interiores
    std::set<std::string> town;
    auto addRefs = [&](const std::vector<const Record*>& refs) {
        std::vector<SubRecord> ss, bs;
        std::vector<uint8_t> a, b;
        for (const Record* r : refs) {
            if (r->type != fourcc("REFR") || !esm.subRecords(*r, ss, a)) continue;
            for (const SubRecord& s : ss) {
                if (s.type != fourcc("NAME") || s.size < 4) continue;
                uint32_t id;
                std::memcpy(&id, s.data, 4);
                const Record* base = esm.byFormId(id);
                if (!base || !esm.subRecords(*base, bs, b)) continue;
                for (const SubRecord& m : bs)
                    if (m.type == fourcc("MODL") && m.size > 1)
                        town.insert(BsaArchive::normalize("meshes\\" + std::string(reinterpret_cast<const char*>(m.data), strnlen(reinterpret_cast<const char*>(m.data), m.size))));
            }
        }
    };
    Worldspace ws;
    std::string err;
    if (ws.open(esm, "MegatonWorld", &err)) {
        int x0, y0, x1, y1;
        ws.bounds(x0, y0, x1, y1);
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x)
                if (const auto* c = ws.cell(x, y)) addRefs(c->refs);
    } else std::fprintf(stderr, "%s\n", err.c_str());
    for (const Record& r : esm.records())
        if (r.type == fourcc("CELL") && !esm.inWorldspace(r) && BsaArchive::normalize(esm.editorId(r)).find("megaton") != std::string::npos)
            addRefs(esm.cellChildren(r));

    const std::vector<std::string> nifs = gd.list("meshes\\", ".nif");
    std::map<std::string, size_t> files, blocks, inTown;
    std::map<std::string, std::string> example;
    std::map<std::string, std::set<std::string>> townFiles;
    std::mutex mu;
    std::atomic<size_t> next{0}, bad{0};
    auto work = [&] {
        std::map<std::string, size_t> f, bl, tw;
        std::map<std::string, std::string> ex;
        std::map<std::string, std::set<std::string>> tf;
        std::vector<uint8_t> buf;
        for (size_t i; (i = next++) < nifs.size();) {
            NifBlocks h;
            if (!gd.read(nifs[i], buf) || !readNifBlocks(buf.data(), buf.size(), h)) { ++bad; continue; }
            const bool here = town.count(nifs[i]) != 0;
            std::set<std::string> seen;
            for (uint16_t t : h.blockType) {
                const std::string& n = h.typeNames[t];
                if (!effectType(n)) continue;
                ++bl[n];
                seen.insert(n);
            }
            for (const std::string& n : seen) {
                ++f[n];
                ex.emplace(n, nifs[i]);
                if (here) ++tw[n], tf[nifs[i]].insert(n);
            }
        }
        std::lock_guard<std::mutex> lk(mu);
        for (auto& [k, v] : f) files[k] += v;
        for (auto& [k, v] : bl) blocks[k] += v;
        for (auto& [k, v] : tw) inTown[k] += v;
        for (auto& [k, v] : ex) example.emplace(k, v);
        for (auto& [k, v] : tf) townFiles[k].insert(v.begin(), v.end());
    };
    std::vector<std::thread> pool;
    for (unsigned i = 0, n = std::max(1u, std::min(6u, std::thread::hardware_concurrency() / 2)); i < n; ++i) pool.emplace_back(work);
    for (auto& t : pool) t.join();

    std::vector<std::pair<size_t, std::string>> order;
    for (auto& [k, n] : files) order.push_back({n, k});
    std::sort(order.rbegin(), order.rend());
    std::printf("%zu nif (%zu no se leen), %zu modelos en Megatón\n%6s %7s %5s  tipo\n", nifs.size(), bad.load(), town.size(), "nif", "bloques", "Megat");
    for (auto& [n, k] : order) std::printf("%6zu %7zu %5zu  %-42s %s\n", n, blocks[k], inTown[k], k.c_str(), example[k].c_str());
    std::printf("\nModelos de Megatón con efectos:\n");
    for (auto& [k, v] : townFiles) {
        std::printf("  %s:", k.c_str());
        for (const std::string& t : v) std::printf(" %s", t.c_str());
        std::printf("\n");
    }
    return 0;
}


void print(const NifModel& m, const NifFx& fx) {
    auto nn = [&](int n) { return n >= 0 ? m.nodes[size_t(n)].name.c_str() : "-"; };
    auto cv = [](const char* n, const FxCurve& c) {
        if (!c.present) return;
        std::printf("      %s: %zu claves tipo %d, reloj %.2f-%.2f x%.2f fl %x, vale", n, c.times.size(), c.interp, double(c.clock.start), double(c.clock.stop), double(c.clock.freq), c.clock.flags);
        for (int i = 0; i < 6; ++i) { float v[3]; c.sample(i * 0.5, v); std::printf(" %.2f", double(v[0])); }
        std::printf("\n");
    };
    for (const FxNode& n : fx.nodes) {
        if (n.moves) std::printf("  nodo %s: reloj %.2f-%.2f x%.2f fl %x\n", nn(n.node), double(n.clock.start), double(n.clock.stop), double(n.clock.freq), n.clock.flags);
        std::printf("  nodo %s%s%s\n", nn(n.node), n.moves ? " se mueve" : "", n.billboard >= 0 ? (" mira a la cámara, modo " + std::to_string(n.billboard)).c_str() : "");
        cv("visible", n.visible);
    }
    for (const NifShape& s : m.shapes)
        std::printf("  forma %s nodo %s tex %s%s%s%s%s mezcla %d/%d fl %llx emis %.2f %.2f %.2f alfa %.2f colores %zu tri %zu%s %.2f %.2f %.2f %.2f\n", s.name.c_str(), nn(s.parentNode),
                    s.diffuse.c_str(), s.glow.empty() ? "" : " brillo ", s.glow.c_str(), s.unlit ? " sin luz" : "", s.alphaBlend ? " mezcla" : "", s.blendSrc, s.blendDst, (long long)s.shaderFlags, double(s.emissive[0]), double(s.emissive[1]), double(s.emissive[2]),
                    double(s.materialAlpha), s.colors.size() / 4, s.indices.size() / 3, s.hasFalloff ? " ángulo" : "", double(s.falloff[0]), double(s.falloff[1]), double(s.falloff[2]), double(s.falloff[3]));
    for (const FxShape& s : fx.shapes) {
        std::printf("  cambia la forma %s (emis %.2f %.2f %.2f x%.2f)\n", m.shapes[size_t(s.shape)].name.c_str(), double(s.emissiveBase[0]), double(s.emissiveBase[1]), double(s.emissiveBase[2]), double(s.multBase));
        if (s.hasUv) std::printf("      textura: método %d, centro %.2f %.2f, fijo %.2f %.2f giro %.2f escala %.2f %.2f\n", s.uvMethod, double(s.uvCenter[0]), double(s.uvCenter[1]),
                                 double(s.uvStill[0]), double(s.uvStill[1]), double(s.uvStill[2]), double(s.uvStill[3]), double(s.uvStill[4]));
        const char* n[5] = {"U", "V", "giro", "escala U", "escala V"};
        for (int i = 0; i < 5; ++i) cv(n[i], s.uv[i]);
        cv("alfa", s.alpha); cv("color", s.emissive); cv("intensidad", s.emissiveMult); cv("visible", s.visible);
    }
    for (const FxSystem& s : fx.systems) {
        std::printf("  partículas %s nodo %s%s máx. %d%s tex %s mezcla %d %d/%d trozos %zu emis %.2f %.2f %.2f x%.2f alfa %.2f\n", s.name.c_str(), nn(s.node), s.worldSpace ? " mundo" : " local", s.maxParticles,
                    s.strip ? (" tira de " + std::to_string(s.stripPoints) + " cada " + std::to_string(s.stripStep)).c_str() : "", s.texture.c_str(), s.blend, s.src, s.dst, s.frames.size() / 4,
                    double(s.emissive[0]), double(s.emissive[1]), double(s.emissive[2]), double(s.emissiveMult), double(s.materialAlpha));
        for (const FxEmitter& e : s.emitters) {
            const float* z = e.node >= 0 ? m.nodes[size_t(e.node)].world.r : nullptr;
            std::printf("    emisor %s tipo %d nodo %s (z %.2f %.2f %.2f) medidas %.1f %.1f %.1f veloc. %.2f±%.2f decl %.2f±%.2f plano %.2f±%.2f color %.2f %.2f %.2f %.2f radio %.2f±%.2f vida %.2f±%.2f puntos %zu vt %d ef %d\n", e.name.c_str(), int(e.volume), nn(e.node),
                        z ? double(z[2]) : 0, z ? double(z[5]) : 0, z ? double(z[8]) : 1, double(e.size[0]), double(e.size[1]), double(e.size[2]), double(e.speed), double(e.speedVar), double(e.decl), double(e.declVar), double(e.planar), double(e.planarVar),
                        double(e.color[0]), double(e.color[1]), double(e.color[2]), double(e.color[3]), double(e.radius), double(e.radiusVar), double(e.life), double(e.lifeVar), e.points.size() / 3, e.velocityType, e.emitFrom);
            cv("ritmo", e.rate); cv("encendido", e.on); cv("velocidad", e.speedC); cv("vida", e.lifeC); cv("radio", e.radiusC);
        }
        for (const FxForce& f : s.forces) {
            const float* r = f.node >= 0 ? m.nodes[size_t(f.node)].world.r : nullptr;
            float a[3] = {f.axis[0], f.axis[1], f.axis[2]};
            if (r) for (int i = 0; i < 3; ++i) a[i] = r[i * 3] * f.axis[0] + r[i * 3 + 1] * f.axis[1] + r[i * 3 + 2] * f.axis[2];
            std::printf("    fuerza %s clase %d nodo %s eje %.2f %.2f %.2f (modelo %.2f %.2f %.2f) %.3f decae %.2f tipo %d turb %.2f/%.2f alcance %.1f %.1f mundo %d\n", f.name.c_str(), int(f.kind), nn(f.node), double(f.axis[0]), double(f.axis[1]), double(f.axis[2]),
                        double(a[0]), double(a[1]), double(a[2]), double(f.strength), double(f.decay), f.type, double(f.turbulence), double(f.turbulenceScale), double(f.range), double(f.rangeFalloff), f.worldAligned);
            cv("intensidad", f.strengthC); cv("activa", f.on);
        }
        if (s.hasGrow) std::printf("    crece %.2f (%d) mengua %.2f (%d) base %.2f\n", double(s.grow), s.growGeneration, double(s.fade), s.fadeGeneration, double(s.growBase));
        if (s.hasColor) {
            std::printf("    color: entra %.2f sale %.2f | c1 fin %.2f ini %.2f c2 fin %.2f ini %.2f |", double(s.fadeIn), double(s.fadeOut), double(s.c1End), double(s.c1Start), double(s.c2End), double(s.c2Start));
            for (const auto& c : s.colors) std::printf(" (%.2f %.2f %.2f %.2f)", double(c[0]), double(c[1]), double(c[2]), double(c[3]));
            std::printf("\n");
        }
        if (s.hasSpin) std::printf("    giro %.2f±%.2f ángulo %.2f±%.2f signo al azar %d\n", double(s.spin), double(s.spinVar), double(s.angle), double(s.angleVar), s.spinRandomSign);
        if (s.spawnOnDeath) std::printf("    al morir: %d-%d, %d generaciones, prob. %.2f, vida %.2f±%.2f\n", s.spawnMin, s.spawnMax, s.spawnGenerations, double(s.spawnChance), double(s.spawnLife), double(s.spawnLifeVar));
        for (const FxPlane& p : s.planes) std::printf("    choque %s nodo %s rebote %.2f muere %d nace %d %.0f x %.0f\n", p.sphere ? "esfera" : "plano", nn(p.node), double(p.bounce), p.dieOn, p.spawnOn, double(p.width), double(p.height));
        cv("alfa", s.alphaC); cv("color", s.emissiveC); cv("visible", s.visible);
    }
    for (const std::string& k : fx.skipped) std::printf("  sin leer: %s\n", k.c_str());
}

int showNifs(const std::string& dir, int n, char** paths) {
    EsmFile esm;
    GameData gd;
    if (!openAll(dir, esm, gd)) return 1;
    for (int i = 0; i < n; ++i) {
        std::vector<uint8_t> b;
        NifModel m;
        NifFx fx;
        std::string err;
        const std::string key = BsaArchive::normalize(paths[i]);
        std::printf("%s\n", key.c_str());
        if (!gd.read(key, b) || !loadNif(b.data(), b.size(), m, &err, true)) { std::printf("  no se lee %s\n", err.c_str()); continue; }
        loadNifFx(b.data(), b.size(), m, fx);
        print(m, fx);
    }
    return 0;
}

int statistics(const std::string& dir) {
    EsmFile esm;
    GameData gd;
    if (!openAll(dir, esm, gd)) return 1;
    const std::vector<std::string> nifs = gd.list("meshes\\", ".nif");
    std::map<std::string, std::map<std::string, size_t>> h;
    // Brillo que viene de fuera (XEMI de la referencia): de una luz o de la región
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("REFR")) continue;
        std::vector<SubRecord> ss;
        std::vector<uint8_t> sc;
        if (!esm.subRecords(r, ss, sc)) continue;
        for (const SubRecord& x : ss)
            if (x.type == fourcc("XEMI") && x.size >= 4) {
                uint32_t id;
                std::memcpy(&id, x.data, 4);
                const Record* e = esm.byFormId(id);
                const Record* c = esm.cellOf(r);
                const bool meg = c && BsaArchive::normalize(esm.editorId(*c)).find("megaton") != std::string::npos;
                ++h["XEMI"][(e ? fourccStr(e->type) + " " + esm.editorId(*e) : std::string("?")) + (esm.inWorldspace(r) ? " fuera" : " dentro") + (meg ? " Megaton" : "")];
            }
    }
    std::mutex mu;
    std::atomic<size_t> next{0};
    auto work = [&] {
        std::map<std::string, std::map<std::string, size_t>> l;
        std::vector<uint8_t> buf;
        char t[128];
        auto add = [&](const char* k, const char* f, auto... v) { std::snprintf(t, sizeof(t), f, v...); ++l[k][t]; };
        for (size_t i; (i = next++) < nifs.size();) {
            if (nifs[i].find("\\lod\\") != std::string::npos) continue;
            NifModel m;
            if (!gd.read(nifs[i], buf) || !loadNif(buf.data(), buf.size(), m, nullptr, true)) continue;
            NifFx fx;
            loadNifFx(buf.data(), buf.size(), m, fx);
            for (const std::string& k : fx.skipped) add("sin leer", "%s", k.c_str());
            NifBlocks nb;
            readNifBlocks(buf.data(), buf.size(), nb);
            for (size_t b = 0; b < nb.blockType.size(); ++b)
                if (nb.typeNames[nb.blockType[b]] == "BSShaderNoLightingProperty") {
                    const uint8_t* p = &buf[nb.blockStart[b]];
                    uint32_t extra, fl, n;
                    std::memcpy(&extra, p + 4, 4);
                    if (extra) continue;
                    std::memcpy(&fl, p + 18, 4);
                    std::memcpy(&n, p + 34, 4);
                    float f[4];
                    if (38 + n + 16 > nb.blockSize[b]) continue;
                    std::memcpy(f, p + 38 + n, 16);
                    const bool set = f[2] != f[3];
                    add("desvanecido: bit 0x40, valores", "%d %d", (fl & 0x40) != 0, set);
                }
            {
                size_t n = 0;
                for (uint16_t b : nb.blockType) n += nb.typeNames[b] == "NiParticleSystem" || nb.typeNames[b] == "BSStripParticleSystem";
                l["sistemas"]["en los ficheros"] += n;
                if (n && fx.systems.empty()) {
                    std::string why;
                    for (const std::string& k : fx.skipped) if (k.rfind("sistema", 0) == 0) why += k + "; ";
                    add("nif sin ningún sistema leído", "%s", why.empty() ? nifs[i].c_str() : why.c_str());
                    if (why.find("ritmo") != std::string::npos) add("sin ritmo: carpeta", "%s", nifs[i].substr(7, nifs[i].find(92, 7) - 7).c_str());
                }
            }
            for (const NifShape& s : m.shapes)
                if (s.unlit && s.alphaBlend) add("sin luz con mezcla: luz propia", "%.1f %.1f %.1f %d/%d", double(s.emissive[0]), double(s.emissive[1]), double(s.emissive[2]), s.blendSrc, s.blendDst);
            for (const FxNode& n : fx.nodes) if (n.billboard >= 0) add("modo de cámara", "%d", n.billboard);
            for (const FxSystem& s : fx.systems) {
                ++l["sistemas"]["leídos"];
                add("espacio", "%s", s.worldSpace ? "mundo" : "local");
                add("mezcla", "%d %d/%d", s.blend, s.src, s.dst);
                add("máx. partículas", "%d", s.maxParticles / 50 * 50);
                add("trozos", "%zu", s.frames.size() / 4);
                if (s.hasColor) {
                    add("color c1fin c1ini c2fin c2ini", "%.1f %.1f %.1f %.1f", double(s.c1End), double(s.c1Start), double(s.c2End), double(s.c2Start));
                    add("alfa de los colores", "%d %d %d", s.colors[0][3] > 0.01f, s.colors[1][3] > 0.01f, s.colors[2][3] > 0.01f);
                }
                for (const FxEmitter& e : s.emitters) {
                    add("plano ±", "%.1f", double(e.planarVar));
                    add("declinación ±", "%.1f ± %.1f", double(e.decl), double(e.declVar));
                    if (e.volume == FxVolume::Mesh) add("malla veloc/desde", "%d %d", e.velocityType, e.emitFrom);
                    add("vida ± frente a vida", "%s", e.lifeVar == 0 ? "0" : e.lifeVar <= e.life ? "menor" : e.lifeVar <= 2 * e.life ? "hasta el doble" : "más");
                    add("velocidad ± frente a velocidad", "%s", e.speedVar == 0 ? "0" : e.speedVar <= e.speed ? "menor" : e.speedVar <= 2 * e.speed ? "hasta el doble" : "más");
                }
                // Caída hasta un plano que mata o hace rebotar: la gravedad que haría falta para llegar dentro de la vida
                for (const FxForce& f : s.forces)
                    for (const FxPlane& pl : s.planes) {
                        if (f.kind != FxForce::Gravity || f.type || pl.sphere || pl.node < 0 || s.emitters.empty()) continue;
                        const FxEmitter& e = s.emitters[0];
                        if (e.node < 0) continue;
                        const NifXform &E = m.nodes[size_t(e.node)].world, &P = m.nodes[size_t(pl.node)].world;
                        const float drop = E.t[2] - P.t[2], up = E.r[8] * std::cos(e.decl) * e.speed, T = e.life;
                        if (drop > 1) add("gravedad: fichero / necesaria", "%.0f / %.0f caida %.0f sube %.0f vida %.2f %s", double(f.strength), double(2 * (drop + up * T) / (T * T)), double(drop), double(up), double(T), nifs[i].substr(nifs[i].rfind(92) + 1).c_str());
                    }
                for (const FxForce& f : s.forces)
                    add("fuerza clase/tipo/turb/decae/fuerza", "%d %d %d %d %.0f", int(f.kind), f.type, f.turbulence != 0, f.decay != 0, double(f.kind ? 0 : f.strength / 100) * 100);
            }
        }
        std::lock_guard<std::mutex> lk(mu);
        for (auto& [k, v] : l) for (auto& [a, n] : v) h[k][a] += n;
    };
    std::vector<std::thread> pool;
    for (unsigned i = 0, n = std::max(1u, std::min(6u, std::thread::hardware_concurrency() / 2)); i < n; ++i) pool.emplace_back(work);
    for (auto& t : pool) t.join();
    for (auto& [k, v] : h) {
        std::vector<std::pair<size_t, std::string>> o;
        for (auto& [a, n] : v) o.push_back({n, a});
        std::sort(o.rbegin(), o.rend());
        std::printf("%s:", k.c_str());
        for (size_t i = 0; i < o.size() && i < 40; ++i) std::printf(" [%s]x%zu", o[i].second.c_str(), o[i].first);
        std::printf("\n");
    }
    return 0;
}

// Dónde hay efectos en una celda interior o en un mundo (para buscar el encuadre)
int places(const std::string& dir, const std::string& where, const std::string& filter) {
    EsmFile esm;
    GameData gd;
    if (!openAll(dir, esm, gd)) return 1;
    auto show = [&](const CellScene& sc, const std::string& at) {
        for (const Placement& p : sc.placements) {
            const NifModel& m = sc.models[size_t(p.model)];
            size_t beams = 0;
            for (const NifShape& s : m.shapes) beams += s.unlit && s.alphaBlend;
            if ((!m.fx && !beams) || p.hidden) continue;
            const std::string& key = sc.modelKeys[size_t(p.model)];
            if (!filter.empty() && key.find(filter) == std::string::npos) continue;
            std::printf("%s %08X (%.0f, %.0f, %.0f) r %.0f: %zu partículas, %zu haces, %zu nodos%s %s\n", at.c_str(), p.refId, double(p.center[0]), double(p.center[1]), double(p.center[2]),
                        double(p.radius), m.fx ? m.fx->systems.size() : 0, beams, m.fx ? m.fx->nodes.size() : 0, p.emits ? p.emitRegion ? " luz de región" : " luz de lámpara" : "", key.c_str());
        }
    };
    std::string err;
    CellScene sc;
    if (buildCell(esm, gd, where, sc, &err)) { show(sc, where); return 0; }
    Worldspace ws;
    if (!ws.open(esm, where, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
    int x0, y0, x1, y1;
    ws.bounds(x0, y0, x1, y1);
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x)
            if (const auto* c = ws.cell(x, y)) {
                CellScene s;
                addReferences(esm, gd, c->refs, s);
                show(s, std::to_string(x) + "," + std::to_string(y));
            }
    return 0;
}

// Formas sin mezcla en el fichero pero con opacidad de menos de 1 (el juego las mezcla igual), y formas sin luz con color propio
int thinShapes(const std::string& dir) {
    EsmFile esm;
    GameData gd;
    if (!openAll(dir, esm, gd)) return 1;
    const std::vector<std::string> nifs = gd.list("meshes\\", ".nif");
    std::map<std::string, std::vector<std::string>> rows;
    std::mutex mu;
    std::atomic<size_t> next{0};
    auto work = [&] {
        std::map<std::string, std::vector<std::string>> l;
        std::vector<uint8_t> buf;
        for (size_t i; (i = next++) < nifs.size();) {
            NifModel m;
            if (!gd.read(nifs[i], buf) || !loadNif(buf.data(), buf.size(), m, nullptr, true)) continue;
            for (const NifShape& s : m.shapes) {
                char t[160];
                const std::string who = nifs[i].substr(7) + " " + s.name;
                const float hi = std::max({s.emissive[0], s.emissive[1], s.emissive[2]}), lo = std::min({s.emissive[0], s.emissive[1], s.emissive[2]});
                if (s.materialAlpha < 1 && s.propertyTypes.find("NiAlphaProperty") == std::string::npos) {
                    std::snprintf(t, sizeof t, "A opacidad %.2f%s", double(s.materialAlpha), s.unlit ? " sin luz" : "");
                    l[t].push_back(who);
                }
                if (s.paintedShadow() && !s.colors.empty()) {  // sombras pintadas (negras) y cristales (de color)
                    unsigned top = 0;
                    for (size_t k = 0; k < s.colors.size(); ++k) if (k % 4 != 3) top = std::max<unsigned>(top, s.colors[k]);
                    std::snprintf(t, sizeof t, "C sin textura, el color más claro %3u-%3u%s", top / 32 * 32, top / 32 * 32 + 31, s.doubleSided ? ", dos caras" : "");
                    l[t].push_back(who);
                }
                if (s.unlit && !s.externalEmit && hi > 0 && (lo < 0.95f || hi > 1.05f)) {
                    std::snprintf(t, sizeof t, "B color propio, %s, %d/%d, %s", s.alphaBlend ? "mezcla" : "opaca", s.blendSrc, s.blendDst, hi - lo < 0.05f ? "gris" : "de color");
                    std::snprintf(t + std::strlen(t), sizeof t - std::strlen(t), " %.0f", double(hi) * 4);
                    l[t].push_back(who);
                }
            }
        }
        std::lock_guard<std::mutex> lk(mu);
        for (auto& [k, v] : l) rows[k].insert(rows[k].end(), v.begin(), v.end());
    };
    std::vector<std::thread> pool;
    for (unsigned i = 0, n = std::max(1u, std::min(6u, std::thread::hardware_concurrency() / 2)); i < n; ++i) pool.emplace_back(work);
    for (auto& t : pool) t.join();
    for (auto& [k, v] : rows) {
        std::sort(v.begin(), v.end());
        std::printf("%5zu %s\n", v.size(), k.c_str());
        for (size_t i = 0; i < v.size(); i += std::max<size_t>(1, (v.size() + 7) / 8)) std::printf("        %s\n", v[i].c_str());
    }
    return 0;
}

// Luz propia de las formas iluminadas: cuántas llevan mapa de brillo, de qué tipo y si el fichero está
int glowMaps(const std::string& dir) {
    EsmFile esm;
    GameData gd;
    if (!openAll(dir, esm, gd)) return 1;
    const std::vector<std::string> nifs = gd.list("meshes\\", ".nif");
    struct Row { size_t shapes = 0; std::set<std::string> files; };
    std::map<std::string, Row> rows;
    std::mutex mu;
    std::atomic<size_t> next{0};
    auto work = [&] {
        std::map<std::string, Row> l;
        std::vector<uint8_t> buf;
        for (size_t i; (i = next++) < nifs.size();) {
            NifModel m;
            if (!gd.read(nifs[i], buf) || !loadNif(buf.data(), buf.size(), m, nullptr, true)) continue;
            NifFx fx;
            loadNifFx(buf.data(), buf.size(), m, fx);
            for (size_t k = 0; k < m.shapes.size(); ++k) {
                const NifShape& s = m.shapes[k];
                if (s.unlit) continue;
                bool lit = s.emissive[0] + s.emissive[1] + s.emissive[2] > 0, moves = false;
                for (const FxShape& f : fx.shapes) moves |= f.shape == int(k) && (f.emissive.present || f.emissiveMult.present);
                if (!lit && !moves) continue;
                const std::string& g = s.glow;
                const size_t at = g.rfind('_');
                const std::string suffix = g.empty() ? "sin mapa" : at == std::string::npos ? "otro" : g.substr(at);
                Row& r = l["tipo " + std::to_string(s.shaderType) + (moves ? " cambia " : " fija   ") + suffix + (g.empty() || gd.exists(g) ? "" : " (NO ESTÁ)")];
                ++r.shapes;
                r.files.insert(nifs[i]);
            }
        }
        std::lock_guard<std::mutex> lk(mu);
        for (auto& [k, v] : l) rows[k].shapes += v.shapes, rows[k].files.insert(v.files.begin(), v.files.end());
    };
    std::vector<std::thread> pool;
    for (unsigned i = 0, n = std::max(1u, std::min(6u, std::thread::hardware_concurrency() / 2)); i < n; ++i) pool.emplace_back(work);
    for (auto& t : pool) t.join();
    for (auto& [k, v] : rows) {
        std::printf("%6zu formas %5zu nif  %s:", v.shapes, v.files.size(), k.c_str());
        size_t n = 0;
        for (const std::string& f : v.files) if (n++ % std::max<size_t>(1, v.files.size() / 6) == 0) std::printf(" %s", f.c_str() + 7);
        std::printf("\n");
    }
    return 0;
}

// Por SceneFx, como en las gafas. Láminas de polvo (FXDustMeshSky01, el viento de Megatón): con ellas de cara al ojo, la
// textura tiene que correr a lo largo. Carteles del modo 5 (llamas): su Z hacia arriba y su Y hacia el ojo.
int orientation(const std::string& dir) {
    EsmFile esm;
    GameData gd;
    if (!openAll(dir, esm, gd)) return 1;
    int bad = 0;
    auto check = [&](bool ok, const char* what, const std::string& nif, float v) {
        std::printf("%s %s: %.2f  %s\n", ok ? "OK  " : "MAL ", what, double(v), nif.c_str());
        bad += !ok;
    };
    const float eyes[4][3] = {{900, 0, 20}, {-300, -800, 100}, {0, 700, -200}, {500, 500, 400}};
    for (const char* path : {"meshes\\effects\\ambient\\fxdustmeshsky01.nif", "meshes\\effects\\ambient\\fxdustmeshtube01.nif",
                             "meshes\\effects\\actorfirefx\\fireball01.nif", "meshes\\effects\\fxfiremeshsmall.nif"}) {
        CellScene sc;
        sc.models.resize(1);
        std::vector<uint8_t> buf;
        NifModel& m = sc.models[0];
        auto fx = std::make_shared<NifFx>();
        if (!gd.read(path, buf) || !loadNif(buf.data(), buf.size(), m) || !loadNifFx(buf.data(), buf.size(), m, *fx)) { check(false, "no se lee", path, 0); continue; }
        m.fx = fx;
        Placement p;
        p.model = 0;
        const float a = 0.7f;  // girada en planta, como cualquier referencia
        const float mat[16] = {std::cos(a), std::sin(a), 0, 0, -std::sin(a), std::cos(a), 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        std::memcpy(p.m, mat, sizeof(mat));
        p.radius = 5000;
        sc.placements.push_back(p);
        for (const float* eye : eyes) {
            SceneFx scene;
            FxFrame frame;
            FxView view;
            std::memcpy(view.eye, eye, 12);
            const float l = std::sqrt(eye[0] * eye[0] + eye[1] * eye[1] + eye[2] * eye[2]);
            for (int k = 0; k < 3; ++k) view.fwd[k] = -eye[k] / l;
            std::vector<FxShapeState> st[2];
            for (int k = 0; k < 2; ++k) {
                view.time = 1 + k * 0.1, view.dt = 0.1f;
                frame.begin(view);
                scene.update(sc, view, frame, [](int) { return 0u; }, {});
                if (const auto* s = scene.shapes(0)) st[k] = *s;
            }
            if (st[1].size() != m.shapes.size()) { check(false, "sin estado", path, 0); continue; }
            for (const FxNode& n : fx->nodes)
                if (n.billboard == 5)
                    for (size_t i = 0; i < m.shapes.size(); ++i) {
                        if (m.shapes[i].parentNode != n.node) continue;
                        const NifXform w = st[1][i].delta * m.nodes[size_t(n.node)].world;  // en el espacio de la colocación
                        const float up = w.r[8];
                        const float x = w.r[1] * mat[0] + w.r[4] * mat[4], y = w.r[1] * mat[1] + w.r[4] * mat[5];
                        const float at[2] = {w.t[0] * mat[0] + w.t[1] * mat[4], w.t[0] * mat[1] + w.t[1] * mat[5]};
                        const float d[2] = {eye[0] - at[0], eye[1] - at[1]};
                        check(up > 0.999f, "la llama, de pie", path, up);
                        const float face = (x * d[0] + y * d[1]) / std::max(1e-6f, std::hypot(d[0], d[1]));
                        check(face > 0.999f, "la llama, de cara", path, face);
                    }
            for (const FxShape& f : fx->shapes) {
                if (!f.uv[0].present && !f.uv[1].present) continue;
                const NifShape& s = m.shapes[size_t(f.shape)];
                const FxShapeState &s0 = st[0][size_t(f.shape)], &s1 = st[1][size_t(f.shape)];
                auto step = [](float a, float b) { float d = b - a; return d - std::round(d); };
                const float du = step(s0.uvU[2], s1.uvU[2]), dv = step(s0.uvV[2], s1.uvV[2]);
                float flow[3] = {0, 0, 0};
                for (size_t t = 0; t + 2 < s.indices.size(); t += 3) {
                    const float *A = &s.positions[s.indices[t] * 3u], *B = &s.positions[s.indices[t + 1] * 3u], *C = &s.positions[s.indices[t + 2] * 3u];
                    const float *a2 = &s.uvs[s.indices[t] * 2u], *b2 = &s.uvs[s.indices[t + 1] * 2u], *c2 = &s.uvs[s.indices[t + 2] * 2u];
                    const float u1 = b2[0] - a2[0], v1 = b2[1] - a2[1], u2 = c2[0] - a2[0], v2 = c2[1] - a2[1], det = u1 * v2 - u2 * v1;
                    if (std::fabs(det) < 1e-9f) continue;
                    const float P = (-du * v2 + dv * u2) / det, Q = (-dv * u1 + du * v1) / det;
                    float e1[3], e2[3];
                    for (int k = 0; k < 3; ++k) e1[k] = B[k] - A[k], e2[k] = C[k] - A[k];
                    const float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
                    const float area = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                    for (int k = 0; k < 3; ++k) flow[k] += area * (P * e1[k] + Q * e2[k]);
                }
                const float len = std::sqrt(flow[0] * flow[0] + flow[1] * flow[1] + flow[2] * flow[2]);
                if (std::strstr(path, "ambient")) {
                    const float along = len > 0 ? std::fabs(flow[0]) / len : 0;  // las dos son largas en X y ese eje no lo mueve el cartel
                    check(along > 0.95f, "el polvo, a lo largo", path, along);
                } else {
                    check(len > 0 && flow[2] / len > 0.95f, "la llama, sube", path, len > 0 ? flow[2] / len : 0);
                }
            }
        }
    }
    // Las nieblas del metro: al pasar andando a su lado sin girar la cabeza no se mueven (en el juego dependen de hacia
    // dónde se mira); al girarla la siguen, de pie; y se desvanecen al atravesarlas
    for (const char* path : {"meshes\\effects\\ambient\\fxsmokewispslg2x1.nif", "meshes\\effects\\ambient\\fxsmokewisps02.nif"}) {
        CellScene sc;
        sc.models.resize(1);
        std::vector<uint8_t> buf;
        NifModel& m = sc.models[0];
        auto fx = std::make_shared<NifFx>();
        if (!gd.read(path, buf) || !loadNif(buf.data(), buf.size(), m) || !loadNifFx(buf.data(), buf.size(), m, *fx)) { check(false, "no se lee", path, 0); continue; }
        m.fx = fx;
        Placement p;
        p.model = 0;
        const float a = 0.7f, big = 1.4f;
        const float mat[16] = {std::cos(a) * big, std::sin(a) * big, 0, 0, -std::sin(a) * big, std::cos(a) * big, 0, 0, 0, 0, big, 0, 0, 0, 0, 1};
        std::memcpy(p.m, mat, sizeof(mat));
        p.radius = 5000;
        sc.placements.push_back(p);
        SceneFx scene;
        FxFrame frame;
        FxView view;
        // Eje z de la lámina i en el mundo, su eje de arriba y su alfa
        auto look = [&](size_t i, float z[3], float up[3]) {
            view.time += 0.01, view.dt = 0.01f;
            frame.begin(view);
            scene.update(sc, view, frame, [](int) { return 0u; }, {});
            const auto& s = (*scene.shapes(0))[i];
            const NifXform w = s.delta * m.nodes[size_t(m.shapes[i].parentNode)].world;
            for (int k = 0; k < 3; ++k) {
                z[k] = up[k] = 0;
                for (int c = 0; c < 3; ++c) z[k] += mat[c * 4 + k] / big * w.r[c * 3 + 2], up[k] += mat[c * 4 + k] / big * w.r[c * 3 + 1];
            }
            return s.alpha;
        };
        for (size_t i = 0; i < m.shapes.size(); ++i) {
            const NifXform& n = m.nodes[size_t(m.shapes[i].parentNode)].world;
            float at[3] = {0, 0, 0}, z[3], up[3], worst = 1, least = 1, most = 0;
            for (int k = 0; k < 3; ++k) for (int c = 0; c < 3; ++c) at[k] += mat[c * 4 + k] * n.t[c];
            for (float walk = -500; walk <= 500; walk += 10) {  // de frente y a un lado, hasta dejarla atrás
                for (int side = 0; side < 2; ++side) {
                    view.eye[0] = at[0] + (side ? 60.0f : 0.0f), view.eye[1] = at[1] + walk, view.eye[2] = at[2] + 10;
                    view.fwd[0] = 0, view.fwd[1] = 1, view.fwd[2] = 0;
                    const float alpha = look(i, z, up);
                    worst = std::min(worst, std::min(-z[1], up[2]));
                    if (std::fabs(walk) < 1) least = std::min(least, alpha);
                    if (walk < -100) most = std::max(most, alpha);
                }
            }
            check(worst > 0.9999f, "la niebla no gira al pasar", path, worst);
            check(least < 0.01f && most > 0.99f, "se desvanece al atravesarla", path, least);
            float follow = 1, jump = 1, was[3] = {0, 0, 0};
            for (int step = -89; step <= 89; ++step) {  // de mirar al suelo a mirar al techo, con la cabeza algo ladeada
                const float pitch = float(step) * 0.0174533f, yaw = 0.9f, roll = 0.2f;
                view.fwd[0] = std::sin(yaw) * std::cos(pitch), view.fwd[1] = std::cos(yaw) * std::cos(pitch), view.fwd[2] = std::sin(pitch);
                const float right[3] = {std::cos(yaw), -std::sin(yaw), 0}, over[3] = {-std::sin(yaw) * std::sin(pitch), -std::cos(yaw) * std::sin(pitch), std::cos(pitch)};
                for (int k = 0; k < 3; ++k) view.side[k] = right[k] * std::cos(roll) + over[k] * std::sin(roll);
                look(i, z, up);
                follow = std::min(follow, -(z[0] * view.fwd[0] + z[1] * view.fwd[1] + z[2] * view.fwd[2]));
                if (step > -89) jump = std::min(jump, up[0] * was[0] + up[1] * was[1] + up[2] * was[2]);
                std::memcpy(was, up, sizeof(was));
            }
            check(follow > 0.9999f, "sigue a la mirada", path, follow);
            check(jump > 0.99f, "sin saltos al mirar arriba", path, jump);
        }
    }
    {   // Las motas y nubes de polvo, todas paralelas a la pantalla
        const char* path = "meshes\\effects\\ambient\\fxdustsimple01nomesh.nif";
        CellScene sc;
        sc.models.resize(1);
        std::vector<uint8_t> buf;
        NifModel& m = sc.models[0];
        auto fx = std::make_shared<NifFx>();
        const bool read = gd.read(path, buf) && loadNif(buf.data(), buf.size(), m) && loadNifFx(buf.data(), buf.size(), m, *fx);
        check(read, "se lee", path, 1);
        if (read) {
            m.fx = fx;
            sc.fxTexture.assign(1, std::vector<int>(fx->systems.size(), 0));
            Placement p;
            p.model = 0, p.radius = 5000;
            for (int k = 0; k < 4; ++k) p.m[k * 5] = 1;
            sc.placements.push_back(p);
            SceneFx scene;
            FxFrame frame;
            float worst = 0;
            size_t quads = 0;
            for (int i = 0; i < 40; ++i) {
                FxView v;
                v.eye[1] = -600 + 30.0f * float(i), v.eye[2] = 40, v.fwd[0] = 0.6f, v.fwd[1] = 0.8f, v.time = 1 + i / 20.0, v.dt = 0.05f;
                frame.begin(v);
                scene.update(sc, v, frame, [](int t) { return uint32_t(t + 1); }, {});
                frame.finish();
                for (size_t q = 0; q + 3 < frame.vertices.size(); q += 4, ++quads)
                    for (size_t c = 1; c < 4; ++c) {
                        const float *A = frame.vertices[q].pos, *B = frame.vertices[q + c].pos;
                        worst = std::max(worst, std::fabs((B[0] - A[0]) * 0.6f + (B[1] - A[1]) * 0.8f));
                    }
            }
            check(quads > 100 && worst < 0.05f, "el polvo, paralelo a la pantalla", path, worst);
        }
    }
    std::printf(bad ? "%d fallos\n" : "todo bien\n", bad);
    return bad ? 1 : 0;
}

// El viento del tiempo que hace arrastra las partículas de los modelos que traen BSWindModifier: cuánto se va cada
// explosión hacia el norte en un segundo. Los modelos solo hacen caso a un 3 % del viento (con el más fuerte, 3 unidades
// por segundo: apenas se ve), así que aquí sopla cien veces más de lo que puede, para que no lo tape el azar
int windCheck(const std::string& dir) {
    EsmFile esm;
    GameData gd;
    if (!openAll(dir, esm, gd)) return 1;
    bool ok = true;
    for (const char* path : {"effects\\explosiongrenadefrag.nif", "effects\\explosionnukacaps.nif"}) {
        double north[2] = {0, 0};
        for (int windy = 0; windy < 2; ++windy) {
            BurstFx fx(gd, BurstFx::addOnsOf(esm));
            const int model = fx.want(path);
            if (model < 0) return 1;
            const float at[3] = {0, 0, 0}, up[3] = {0, 0, 1};
            float m[16];
            aimMatrix(at, up, true, 0, m);
            BurstSpec spec;
            fx.launch(model, m, spec);
            FxView v;
            v.eye[1] = -1000;
            v.wind[1] = windy ? 10000.0f : 0.0f;
            FxFrame frame;
            for (int i = 0; i < 72; ++i) {
                v.dt = 1.0f / 72, v.time = i / 72.0;
                fx.tick(v.dt);
                frame.begin(v);
                fx.update(v, frame, [](int t) { return uint32_t(t + 1); });
                frame.finish();
            }
            for (const FxVertex& x : frame.vertices) north[windy] += double(x.pos[1]) / double(frame.vertices.size());
        }
        const double moved = north[1] - north[0];
        std::printf("%s: %.1f unidades hacia el norte con un viento cien veces el máximo\n", path, moved);
        ok = ok && moved > 20;
    }
    std::puts(ok ? "todo bien" : "MAL: el viento no las mueve");
    return ok ? 0 : 1;
}

// Los sitios que empiezan por prefix, andando y girando la cabeza a 72 Hz pegado a cada efecto: nada puede encenderse y apagarse
// de un fotograma a otro, ni salir un número roto
int flicker(const std::string& dir, const std::string& prefix) {
    EsmFile esm;
    GameData gd;
    if (!openAll(dir, esm, gd)) return 1;
    int bad = 0, cells = 0, seen = 0;
    std::map<std::string, int> worst;
    for (const Record& c : esm.records()) {
        if (c.type != fourcc("CELL")) continue;
        const std::string id = esm.editorId(c);
        if (id.rfind(prefix, 0) != 0) continue;
        CellScene sc;
        std::string err;
        if (!buildCell(esm, gd, id, sc, &err)) continue;
        ++cells;
        std::vector<std::array<float, 3>> at;
        for (const Placement& p : sc.placements)
            if (p.model >= 0 && sc.models[size_t(p.model)].fx && at.size() < 60) at.push_back({p.m[12], p.m[13], p.m[14]});
        SceneFx fx;
        FxFrame frame;
        FxView v;
        v.dt = 1 / 72.0f;
        float maxStep = 0;
        for (const auto& a : at) {
            std::vector<std::vector<FxShapeState>> was(sc.placements.size()), was2(sc.placements.size());
            float light1 = -1, light2 = -1;
            for (int f = 0; f < 144; ++f) {
                const float k = f / 72.0f, yaw = 0.8f * std::sin(k * 2.2f), pitch = 0.5f * std::sin(k * 3.1f);
                const float side = 60 * std::sin(k * 1.7f);
                v.eye[0] = a[0] + side, v.eye[1] = a[1] - 160 + 150 * k, v.eye[2] = a[2] + 20;
                v.fwd[0] = -std::sin(yaw) * std::cos(pitch), v.fwd[1] = std::cos(yaw) * std::cos(pitch), v.fwd[2] = std::sin(pitch);
                v.side[0] = std::cos(yaw), v.side[1] = std::sin(yaw), v.side[2] = 0;
                v.time += double(v.dt);
                frame.begin(v);
                fx.update(sc, v, frame, [](int) { return 0u; }, {});
                for (const FxVertex& q : frame.vertices) if (!std::isfinite(q.pos[0] + q.pos[1] + q.pos[2])) { ++worst["vertice roto en " + id]; break; }
                for (size_t i = 0; i < sc.placements.size(); ++i) {
                    const auto* s = sc.placements[i].model >= 0 ? fx.shapes(int(i)) : nullptr;
                    if (!s) continue;
                    ++seen;
                    if (was[i].size() == s->size() && was2[i].size() == s->size())
                        for (size_t n = 0; n < s->size(); ++n) {
                            auto val = [](const FxShapeState& x) { return x.hidden ? 0.0f : x.alpha; };
                            const float x = val((*s)[n]), y = val(was[i][n]), z = val(was2[i][n]);
                            bool broken = !std::isfinite((*s)[n].alpha);
                            for (float d : (*s)[n].delta.r) broken = broken || !std::isfinite(d);
                            for (float d : (*s)[n].delta.t) broken = broken || !std::isfinite(d);
                            const std::string name = sc.modelKeys[size_t(sc.placements[i].model)] + " forma " + std::to_string(n) + " en " + id;
                            if (broken) ++worst["roto: " + name];
                            else if ((x - y) * (y - z) < 0 && std::min(std::fabs(x - y), std::fabs(y - z)) > 0.25f) ++worst["parpadea: " + name];
                            maxStep = std::max(maxStep, std::fabs(x - y));
                        }
                    was2[i] = was[i], was[i] = *s;
                }
                float light = 0;
                for (size_t q = 0; q < frame.vertices.size(); q += 4) light += frame.vertices[q].color[3] / 255.0f;
                if (light2 >= 0 && (light - light1) * (light1 - light2) < 0 && std::min(std::fabs(light - light1), std::fabs(light1 - light2)) > 0.3f * std::max(6.0f, light1)) ++worst["partículas a saltos en " + id];
                light2 = light1, light1 = light;
            }
        }
        std::printf("%s: %zu efectos, salto mayor %.2f\n", id.c_str(), at.size(), double(maxStep));
    }
    for (const auto& w : worst) std::printf("  %6d  %s\n", w.second, w.first.c_str()), ++bad;
    std::printf("%d sitios, %d estados mirados\n%d mal\n", cells, seen, bad);
    return bad || !cells;
}

}  // namespace

int efectosCommand(int argc, char** argv) {
    if (argc < 4) return 2;
    const std::string what = argv[3];
    if (what == "inventario") return inventory(argv[2]);
    if (what == "brillos") return glowMaps(argv[2]);
    if (what == "opacidad") return thinShapes(argv[2]);
    if (what == "orientacion") return orientation(argv[2]);
    if (what == "memoria" && argc > 4) {
        EsmFile esm;
        GameData gd;
        if (!openAll(argv[2], esm, gd)) return 1;
        for (int i = 4; i < argc; ++i) {
            CellScene sc;
            std::string err;
            if (!buildCell(esm, gd, argv[i], sc, &err)) { std::printf("%s: %s\n", argv[i], err.c_str()); continue; }
            std::set<std::string> glow;
            size_t shapes = 0, lit = 0;
            for (const NifModel& m : sc.models) for (const NifShape& s : m.shapes) ++shapes, lit += !s.glow.empty(), glow.insert(s.glow);
            std::vector<uint8_t> buf;
            double all = 0, extra = 0;
            int n = 0;
            for (const std::string& t : sc.textures) {
                Image im;
                if (!gd.read(t, buf) || !decodeDds(buf.data(), buf.size(), im, 1024)) continue;
                const double mb = im.width * double(im.height) * 4 * 4 / 3 / 1048576;  // RGBA8 con mipmaps, como makeTexture
                all += mb;
                if (glow.count(t)) extra += mb, ++n;
            }
            std::printf("%s: %zu texturas, %.0f MB; %d mapas de brillo, %.0f MB; los usan %zu de %zu formas\n", argv[i], sc.textures.size(), all, n, extra, lit, shapes);
        }
        return 0;
    }
    if (what == "texturas" && argc > 6) {
        EsmFile esm;
        GameData gd;
        if (!openAll(argv[2], esm, gd)) return 1;
        Worldspace ws;
        std::string err;
        if (!ws.open(esm, argv[4], &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
        for (int i = 5; i + 1 < argc; i += 2)
            for (int radius : {2, 3}) {
                CellScene sc;
                const int cx = std::atoi(argv[i]), cy = std::atoi(argv[i + 1]);
                for (int y = cy - radius; y <= cy + radius; ++y)
                    for (int x = cx - radius; x <= cx + radius; ++x)
                        if (const auto* c = ws.cell(x, y)) addReferences(esm, gd, c->refs, sc);
                double mb[2] = {0, 0}, triangles = 0;
                size_t bigger = 0, shapes = 0;
                std::vector<uint8_t> buf;
                for (const std::string& t : sc.textures) {
                    if (!gd.read(t, buf)) continue;
                    size_t bytes[2] = {0, 0};
                    for (int k = 0; k < 2; ++k) {
                        Image im;
                        GameOptions o;
                        o.textures = k;
                        const int size = o.objectTextureSize();
                        if (ddsBlocks(buf.data(), buf.size(), im, size)) bytes[k] = im.blocks.size();
                        else if (decodeDds(buf.data(), buf.size(), im, size)) bytes[k] = im.rgba.size() * 4 / 3;
                        mb[k] += double(bytes[k]) / 1048576;
                    }
                    bigger += bytes[1] > bytes[0];
                }
                for (const Placement& p : sc.placements)
                    if (!p.hidden && p.model >= 0)
                        for (const NifShape& s : sc.models[size_t(p.model)].shapes) ++shapes, triangles += double(s.indices.size() / 3);
                std::printf("%s %d,%d, %d celdas alrededor: %zu texturas, normales %.0f MB, altas %.0f MB (cambian %zu); %zu colocadas, %zu formas, %.0f mil triángulos\n",
                            argv[4], cx, cy, radius, sc.textures.size(), mb[0], mb[1], bigger, sc.placements.size(), shapes, triangles / 1000);
            }
        return 0;
    }
    if (what == "viento") return windCheck(argv[2]);
    if (what == "parpadeo") return flicker(argv[2], argc > 4 ? argv[4] : "Vault101");
    if (what == "datos") return statistics(argv[2]);
    if (what == "sitios" && argc > 4) return places(argv[2], argv[4], argc > 5 ? argv[5] : "");
    if (what == "nif" && argc > 4) return showNifs(argv[2], argc - 4, argv + 4);
    return 2;
}
