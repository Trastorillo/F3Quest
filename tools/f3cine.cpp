// f3info cine <Data> <toma> <planos> <salida.mp4> [desde] [hasta] [ancho] [ffmpeg]
//     Un vídeo en tercera persona de lo que apuntó «red internet grabar»: el mundo del anfitrión, él con su ropa y su arma, y los
//     personajes de alrededor. Con salida.png en vez de .mp4: solo ese momento (desde).
//     planos: una línea por momento, «segundo rumbo distancia altura»; rumbo respecto al cuerpo (0: detrás, 180: de frente). Entre
//     dos líneas la cámara va de una a otra; con «corte» detrás, salta a esa.
// Con F3_RELIEVE=1, como en el modo Quality.
#include "coop_friends.h"
#include <fstream>
#include <sstream>

#include "net/look.h"
#include "world/actor.h"
#include "world/combat_anim.h"
#include "world/exterior.h"
#include "world/friend_body.h"
#include "world/fx.h"
#include "world/relief.h"
#include "world/skyline.h"
#include "world/spot.h"
#include "world/sun_shadow.h"
#include "world/weather.h"

bool cineData(const std::string& dir, EsmFile& esm, GameData& gd);
void cineMerge(CellScene& dst, CellScene&& src);

namespace {

struct Take {
    std::vector<std::pair<double, f3net::Pose>> poses;
    std::vector<std::pair<double, f3net::Look>> looks;
    std::map<uint32_t, std::vector<std::pair<double, f3net::ActorState>>> actors;
    std::vector<uint8_t> world;
    double hour = 12;
    bool read(const std::string& path) {
        std::ifstream f(path, std::ios::binary);
        char kind;
        double t, t0 = -1;
        uint32_t n;
        std::vector<uint8_t> b;
        while (f.read(&kind, 1) && f.read(reinterpret_cast<char*>(&t), 8) && f.read(reinterpret_cast<char*>(&n), 4)) {
            b.resize(n);
            if (!f.read(reinterpret_cast<char*>(b.data()), n)) break;
            if (kind == 'P' && n >= 160 && n <= sizeof(f3net::Pose)) {  // las tomas de la 3.1 no traen los dedos
                if (t0 < 0) t0 = t;
                f3net::Pose p;
                std::memcpy(&p, b.data(), n);
                poses.push_back({t, p});
            }
            if (kind == 'L')
                if (f3net::Look l; f3net::unpackLook(b, l)) looks.push_back({t, l});
            if (kind == 'A')
                if (const f3net::Packet k = f3net::unpack(b.data(), b.size()); k.kind == f3net::Kind::kActors)
                    for (const auto& a : k.actors.all) actors[a.ref].push_back({t, a});
            if (kind == 'W') world = b;
            if (kind == 'H') std::memcpy(&hour, b.data(), 8);
        }
        for (auto& p : poses) p.first -= t0;
        for (auto& p : looks) p.first -= t0;
        for (auto& a : actors) for (auto& p : a.second) p.first -= t0;
        return poses.size() > 10 && !looks.empty();
    }
    f3net::Pose at(double t) const {
        auto i = std::lower_bound(poses.begin(), poses.end(), t, [](const auto& p, double x) { return p.first < x; });
        if (i == poses.begin()) return i->second;
        if (i == poses.end()) return poses.back().second;
        const auto& a = i[-1];
        return f3net::blend(a.second, i->second, float((t - a.first) / std::max(1e-6, i->first - a.first)));
    }
};

struct Key { double t; float turn, far, up; bool cut; };

// Una forma con piel, ya puesta en el mundo. m: del espacio de los huesos al mundo, o nullptr si ya están en él
void skinned(NifShape& sh, const std::vector<NifXform>& bones, const float* m) {
    std::vector<NifXform> pal;
    const bool rigid = !sh.skinned;
    if (!rigid) skinPalette(sh.skin, bones, pal);
    const std::vector<float>&p = rigid ? sh.positions : sh.rawPositions, &n = rigid ? sh.normals : sh.rawNormals;
    const std::vector<int8_t>& tg = rigid || sh.rawTangents.empty() ? sh.tangents : sh.rawTangents;
    const size_t nv = p.size() / 3;
    const bool normals = n.size() == nv * 3, tangents = tg.size() == nv * 4;
    std::vector<float> P(nv * 3), N(normals ? nv * 3 : 0);
    std::vector<int8_t> T(tangents ? nv * 4 : 0);
    auto out = [&](const float v[3], bool dir, float* to) {
        for (int r = 0; r < 3; ++r) to[r] = m ? m[r] * v[0] + m[4 + r] * v[1] + m[8 + r] * v[2] + (dir ? 0 : m[12 + r]) : v[r];
    };
    for (size_t v = 0; v < nv; ++v) {
        float a[3] = {0, 0, 0}, b[3] = {0, 0, 0}, c[3] = {0, 0, 0}, o[3], w3[3];
        const float t3[3] = {tangents ? float(tg[v * 4]) : 0, tangents ? float(tg[v * 4 + 1]) : 0, tangents ? float(tg[v * 4 + 2]) : 0};
        if (rigid) {
            std::memcpy(a, &p[v * 3], 12);
            if (normals) std::memcpy(b, &n[v * 3], 12);
            std::memcpy(c, t3, 12);
        } else {
            float all = 0;
            for (size_t k = 0; k < 4; ++k) all += std::max(0.0f, sh.skin.vWeight[v * 4 + k]);
            for (size_t k = 0; k < 4 && all > 0; ++k) {
                const float w = sh.skin.vWeight[v * 4 + k] / all;
                if (w <= 0) continue;
                const NifXform& x = pal[sh.skin.vBone[v * 4 + k]];
                x.apply(&p[v * 3], o);
                for (int q = 0; q < 3; ++q) a[q] += w * o[q];
                if (normals) { x.applyDir(&n[v * 3], o); for (int q = 0; q < 3; ++q) b[q] += w * o[q]; }
                if (tangents) { x.applyDir(t3, o); for (int q = 0; q < 3; ++q) c[q] += w * o[q]; }
            }
        }
        out(a, false, &P[v * 3]);
        if (normals) out(b, true, &N[v * 3]);
        if (tangents) {
            out(c, true, w3);
            const float l = std::sqrt(w3[0] * w3[0] + w3[1] * w3[1] + w3[2] * w3[2]) + 1e-6f;
            for (int q = 0; q < 3; ++q) T[v * 4 + size_t(q)] = int8_t(std::lround(w3[q] / l * 127));
            T[v * 4 + 3] = tg[v * 4 + 3];
        }
    }
    sh.positions.swap(P);
    if (normals) sh.normals.swap(N);
    if (tangents) sh.tangents.swap(T);
    sh.skinned = false;
}
void moved(NifShape& s, const NifXform& w) {
    float o[3];
    for (size_t v = 0; v + 2 < s.positions.size(); v += 3) w.apply(&s.positions[v], o), std::memcpy(&s.positions[v], o, 12);
    for (size_t v = 0; v + 2 < s.normals.size(); v += 3) w.applyDir(&s.normals[v], o), std::memcpy(&s.normals[v], o, 12);
    for (size_t v = 0; v + 3 < s.tangents.size(); v += 4) {
        const float t[3] = {float(s.tangents[v]), float(s.tangents[v + 1]), float(s.tangents[v + 2])};
        w.applyDir(t, o);
        const float l = std::sqrt(o[0] * o[0] + o[1] * o[1] + o[2] * o[2]) + 1e-6f;
        for (int q = 0; q < 3; ++q) s.tangents[v + size_t(q)] = int8_t(std::lround(o[q] / l * 127));
    }
}
void addPosed(CellScene& sc, NifModel&& m, std::vector<int>&& tex, const float at[3]) {
    Placement p{};
    p.model = int(sc.models.size());
    p.m[0] = p.m[5] = p.m[10] = p.m[15] = 1;
    p.center[0] = at[0], p.center[1] = at[1], p.center[2] = at[2] + 65, p.radius = 170, p.actor = true;
    sc.models.push_back(std::move(m)), sc.shapeTexture.push_back(std::move(tex)), sc.modelRig.push_back(-1), sc.modelKeys.push_back("alguien");
    sc.placements.push_back(p);
}

// Un personaje de la escena, con lo que se supo de él
struct Extra {
    int model, rig;
    float scale;
    float phase, walked = 0, blend = 0;   // blend: 0 parado, 1 andando
    const std::vector<std::pair<double, f3net::ActorState>>* track;
    std::shared_ptr<const KfAnim> walk;
    float walkSpeed = 0;
};

std::vector<float> soft(const std::vector<float>& in, float sigma) {  // sigma en fotogramas
    const int r = int(sigma * 3);
    std::vector<float> out(in.size());
    for (int i = 0; i < int(in.size()); ++i) {
        float s = 0, w = 0;
        for (int k = -r; k <= r; ++k) {
            const float g = std::exp(-0.5f * float(k * k) / (sigma * sigma));
            s += g * in[size_t(std::clamp(i + k, 0, int(in.size()) - 1))], w += g;
        }
        out[size_t(i)] = s / w;
    }
    return out;
}

}  // namespace

int cineCommand(int argc, char** argv) {
    if (argc < 6) return 2;
    const std::string out = argv[5];
    const bool one = out.size() > 4 && out.compare(out.size() - 4, 4, ".png") == 0;
    Take take;
    if (!take.read(argv[3])) return std::puts("esa toma no se lee"), 1;
    std::vector<Key> keys;
    {
        std::ifstream f(argv[4]);
        for (std::string l; std::getline(f, l);) {
            std::istringstream s(l);
            Key k{};
            std::string w;
            if (s >> k.t >> k.turn >> k.far >> k.up) k.cut = bool(s >> w) && w == "corte", keys.push_back(k);
        }
    }
    if (keys.empty()) return std::puts("sin planos"), 1;
    const double from = argc > 6 ? std::atof(argv[6]) : 0, to = std::min(argc > 7 && !one ? std::atof(argv[7]) : 1e9, take.poses.back().first);
    const int W = argc > 8 ? std::atoi(argv[8]) : 1280, H = W * 9 / 16;
    constexpr double kFps = 30;
    const double t00 = seconds();
    auto secs = [&] { return seconds() - t00; };

    EsmFile esm;
    GameData gd;
    QuestDb db;
    std::string err;
    if (!cineData(argv[2], esm, gd) || !db.load(esm, &err)) return 1;
    const uint32_t place = take.poses.front().second.place;
    const Record* where = esm.byFormId(place);
    if (!where || where->type != fourcc("WRLD")) return std::puts("la toma no empieza al aire libre"), 1;
    Worldspace ws;
    if (!ws.open(esm, esm.editorId(*where), &err)) return std::printf("%s\n", err.c_str()), 1;
    Friend me(esm, db, "Camera");
    if (!me.as([&] { return me.w->loadGame(take.world, &err); })) std::printf("el mundo no se carga: %s\n", err.c_str());

    // El sitio, con lo que el anfitrión tenga puesto y quitado
    int lo[2] = {1 << 20, 1 << 20}, hi[2] = {-(1 << 20), -(1 << 20)};
    for (const auto& p : take.poses)
        if (p.second.place == place)
            for (int k = 0; k < 2; ++k) {
                const int c = int(std::floor(p.second.eye[k] / 4096));
                lo[k] = std::min(lo[k], c), hi[k] = std::max(hi[k], c);
            }
    LandTextures land(esm, gd);
    CellScene all;
    PreviewWater water;
    bool first = true;
    for (int y = lo[1] - 2; y <= hi[1] + 2; ++y)
        for (int x = lo[0] - 2; x <= hi[0] + 2; ++x) {
            ExteriorCell c;
            if (!buildExteriorCell(esm, gd, ws, land, x, y, true, c, &err)) continue;
            exteriorSpots(esm, c.scene, c.collision, [&](float px, float py) { return c.hasLand ? c.terrain.heightAt(px, py) : -1e9f; });
            for (WaterSurface& s : c.water)
                if (s.placement < 0 || !c.scene.placements[size_t(s.placement)].hidden) water.surfaces.push_back(std::move(s));
            if (first) all = std::move(c.scene), first = false;
            else cineMerge(all, std::move(c.scene));
        }
    exteriorDaylight(all);
    for (Placement& p : all.placements)
        if (p.refId && !p.actor && !p.looks && !p.look) p.hidden = p.hidden || !me.w->refEnabled(p.refId);
    CollisionWorld cw;
    cw.build(all);

    // Los personajes: los que se vieron, donde se vieron. De los demás no se sabe nada
    CombatAnimLibrary clips(gd);
    std::vector<Extra> extras;
    for (Placement& p : all.placements) {
        if (!p.actor) continue;
        p.hidden = true;
        const auto t = take.actors.find(p.refId);
        const int ri = size_t(p.model) < all.modelRig.size() ? all.modelRig[size_t(p.model)] : -1;
        if (t == take.actors.end() || ri < 0) continue;
        Extra e{p.model, ri, std::sqrt(p.m[0] * p.m[0] + p.m[1] * p.m[1] + p.m[2] * p.m[2]), p.animPhase};
        e.track = &t->second;
        const Record* b = esm.byFormId(p.baseId);
        if (b && b->type == fourcc("NPC_"))
            if (const auto set = clips.humanSet(-1, all.rigs[size_t(ri)].anim)) e.walk = set->walkRest ? set->walkRest : set->walk, e.walkSpeed = set->walkRest ? set->walkRestSpeed : set->walkSpeed;
        extras.push_back(e);
        if (one) std::printf("  %s: giro %.2f en la escena y %.2f en la toma\n", b ? esm.editorId(*b).c_str() : "?", std::atan2(p.m[4], p.m[5]), t->second.front().second.yaw);
    }
    std::printf("%zu personajes de %zu vistos (%.1f s)\n", extras.size(), take.actors.size(), secs());

    // Él, con cada ropa y cada arma que ha llevado
    std::map<std::string, int> known;
    for (size_t i = 0; i < all.textures.size(); ++i) known.emplace(all.textures[i], int(i));
    struct Dressed { double t; PlayerBody b; std::vector<int> tex; };
    std::vector<std::unique_ptr<Dressed>> dressed;
    for (const auto& [t, l] : take.looks) {
        auto d = std::make_unique<Dressed>();
        d->t = t;
        const ActorLook a = lookOf(l);
        if (!buildPlayerBody(esm, gd, d->b, l.outfit, &err, true, &a)) { std::printf("cuerpo: %s\n", err.c_str()); continue; }
        loadPlayerLocomotion(gd, d->b, &err);
        const Record* r = l.weapon ? esm.byFormId(l.weapon) : nullptr;
        if (r && r->type == fourcc("WEAP")) loadPlayerWeapon(esm, gd, esm.editorId(*r), d->b, &err);
        std::printf("  a los %.1f s: %zu prendas, arma %s\n", t, l.outfit.size(), r ? esm.editorId(*r).c_str() : "ninguna");
        for (const std::string& s : d->b.textures) {
            const auto [i, fresh] = known.emplace(s, int(all.textures.size()));
            if (fresh) all.textures.push_back(s);
            d->tex.push_back(i->second);
        }
        dressed.push_back(std::move(d));
    }
    if (dressed.empty()) return 1;
    std::vector<Image> images(all.textures.size());
    {
        std::vector<std::thread> crew;
        std::atomic<size_t> next{0};
        for (int k = 0; k < 8; ++k)
            crew.emplace_back([&] {
                std::vector<uint8_t> buf;
                for (size_t i; (i = next++) < images.size();)
                    if (gd.read(all.textures[i], buf)) decodeSceneTexture(all.textures[i], buf, images[i], 1024);
            });
        for (auto& c : crew) c.join();
    }
    std::vector<NifModel> bodies;
    for (const auto& d : dressed) bodies.push_back(d->b.model), bodies.push_back(d->b.weapon);
    PreviewMirrors mirrors;
    if (nifRelief) mirrors.load(gd, all.models), mirrors.load(gd, bodies), setPreviewMirrors(&mirrors);
    movieTextures(images);
    std::printf("escena: %zu objetos, %zu texturas (%.1f s)\n", all.placements.size(), images.size(), secs());

    SkySystem sky;
    if (!sky.open(esm, ws.formId(), &err)) return std::printf("%s\n", err.c_str()), 1;
    if (const auto* ci = ws.cell(lo[0], lo[1]); ci && ci->cell) sky.setRegionWeathers(cellWeathers(esm, *ci->cell));
    if (std::vector<uint8_t> nb; gd.read("meshes\\sky\\atmosphere.nif", nb)) {
        NifModel dm;
        SkyDome dome;
        if (loadNif(nb.data(), nb.size(), dm, &err) && !dm.shapes.empty() && buildSkyDome(dm.shapes[0], dome)) sky.setDome(dome);
    }
    sky.forceWeather(0, true);
    sky.setHour(float(take.hour));
    setPreviewSky(&sky.state());
    for (size_t i = 0; i < water.surfaces.size(); ++i) water.waves.push_back(waterPattern());
    setPreviewWater(&water);
    RegionLight glow;
    exteriorSpotsAt(all, float(take.hour), [&](uint32_t r, float c[3]) { glow.color(esm, r, float(take.hour), c); });

    // La cámara de toda la toma, de una vez: así se sabe lo que viene
    const int total = std::max(1, int(take.poses.back().first * kFps));
    std::vector<float> path[3], turn, pull, high;
    float yaw = take.poses.front().second.headYaw;
    for (int i = 0; i < total; ++i) {
        const f3net::Pose p = take.at(i / kFps);
        for (int k = 0; k < 2; ++k) path[k].push_back(p.eye[k]);
        path[2].push_back(p.eye[2]);
        yaw += std::remainder(p.headYaw - yaw, 6.2831853f);
        turn.push_back(yaw);
    }
    for (int k = 0; k < 3; ++k) path[k] = soft(path[k], k == 2 ? 8.0f : 4.0f);
    turn = soft(turn, 24);
    std::vector<std::array<float, 3>> way(size_t(total), {0, 0, 0});
    std::vector<bool> cut(size_t(total), false);
    for (int i = 0; i < total; ++i) {
        const double t = i / kFps;
        size_t k = 0;
        while (k + 1 < keys.size() && keys[k + 1].t <= t) ++k;
        const Key& a = keys[k];
        const Key& b = k + 1 < keys.size() && !keys[k + 1].cut ? keys[k + 1] : a;
        float x = b.t > a.t ? float((t - a.t) / (b.t - a.t)) : 0;
        x = std::clamp(x, 0.0f, 1.0f), x = x * x * (3 - 2 * x);
        const float az = turn[size_t(i)] + (180 + a.turn + (b.turn - a.turn) * x) * 0.01745329f, up = a.up + (b.up - a.up) * x, far = a.far + (b.far - a.far) * x;
        cut[size_t(i)] = a.cut && std::fabs(a.t - t) < 0.5 / kFps + 1e-6;
        const float flat = std::sqrt(std::max(1.0f, far * far - up * up));
        float d[3] = {-std::sin(az) * flat / far, std::cos(az) * flat / far, up / far}, clear = far;
        const float o[3] = {path[0][size_t(i)], path[1][size_t(i)], path[2][size_t(i)] - 12};
        for (int q = 0; q < 5; ++q) {  // que no se meta en nada, ni roce
            const float side = q == 1 ? 14.0f : q == 2 ? -14.0f : 0, lift = q == 3 ? 12.0f : q == 4 ? -12.0f : 0;
            float e[3] = {d[0] * far + d[1] * side, d[1] * far - d[0] * side, d[2] * far + lift};
            const float l = std::sqrt(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
            for (float& v : e) v /= l;
            CollisionWorld::RayHit hit;
            if (cw.raycast(o, e, far + 20, hit)) clear = std::min(clear, std::max(45.0f, hit.t - 20));
        }
        way[size_t(i)] = {d[0], d[1], d[2]};
        pull.push_back(clear);
    }
    {   // se acerca antes de llegar al estorbo y se aleja con calma, sin mezclar planos distintos
        std::vector<float> least(pull.size());
        for (int i = 0; i < total; ++i) {
            least[size_t(i)] = pull[size_t(i)];
            for (int s : {-1, 1})
                for (int k = 1; k <= 12; ++k) {
                    const int j = i + s * k;
                    if (j < 0 || j >= total || (s > 0 ? cut[size_t(j)] : cut[size_t(j + 1)])) break;
                    least[size_t(i)] = std::min(least[size_t(i)], pull[size_t(j)]);
                }
        }
        for (int a = 0; a < total;) {
            int b = a + 1;
            while (b < total && !cut[size_t(b)]) ++b;
            const auto part = soft({least.begin() + a, least.begin() + b}, 5);
            std::copy(part.begin(), part.end(), pull.begin() + a);
            a = b;
        }
    }

    FILE* pipe = nullptr;
    if (!one) {
        const std::string cmd = "\"\"" + std::string(argc > 9 ? argv[9] : "ffmpeg") + "\" -y -loglevel error -f rawvideo -pix_fmt rgb24 -s " + std::to_string(W) + "x" + std::to_string(H) +
                                " -r 30 -i - -c:v libx264 -preset slow -crf 19 -pix_fmt yuv420p -movflags +faststart \"" + out + "\"\"";
        pipe = _popen(cmd.c_str(), "wb");
        if (!pipe) return std::puts("ffmpeg no arranca"), 1;
    }

    struct Job {
        PreviewCamera cam;
        CellScene people;
        std::shared_ptr<SceneFx> fx;
        FxFrame particles;
        std::shared_ptr<SunDepth> sun, own;
        std::vector<uint8_t> rgb;
    };
    BodyPoseState state;
    std::vector<NifXform> bones, still, stride;
    SceneFx fx;
    SunShadow sunAt;
    std::shared_ptr<SunDepth> sunMap;
    std::vector<Job> jobs;
    const int start = std::max(0, int(from * kFps)), end = one ? start + 1 : std::min(total, int(to * kFps));
    float clock = 0;
    double drawn = secs();
    for (int i = std::max(0, start - 90); i < end; ++i) {
        const double t = i / kFps;
        size_t di = 0;
        while (di + 1 < dressed.size() && dressed[di + 1]->t <= t) ++di;
        const Dressed& d = *dressed[di];
        f3net::Pose p;
        for (int k = 1; k <= 2; ++k) {  // el cuerpo, a 60 por segundo
            p = take.at(t + (k - 2) / (2 * kFps));
            BodyPoseInput in = bodyInputOf(p);
            in.dt = float(1 / (2 * kFps));
            clock += in.dt;
            if (p.onGround) in.ground = [&](float x, float y, float top, float bottom, float& z) { return cw.groundHeight(x, y, top, bottom, z); };
            in.weaponDrawn = p.armed && d.b.hasWeapon();
            posePlayerBody(d.b, state, in, clock, bones);
            poseFriendHead(d.b, state, p, bones);
        }
        Job j;
        const size_t fi = size_t(std::min(i, total - 1));
        for (int k = 0; k < 3; ++k) j.cam.pos[k] = path[k][fi] - (k == 2 ? 12 : 0) + way[fi][size_t(k)] * pull[fi];
        const float look[3] = {path[0][fi] - j.cam.pos[0], path[1][fi] - j.cam.pos[1], path[2][fi] - 22 - j.cam.pos[2]};
        j.cam.heading = std::atan2(look[0], look[1]), j.cam.pitch = std::atan2(look[2], std::hypot(look[0], look[1])), j.cam.fovDeg = 72;
        FxView v;
        std::memcpy(v.eye, j.cam.pos, sizeof v.eye);
        v.fwd[0] = std::sin(j.cam.heading) * std::cos(j.cam.pitch), v.fwd[1] = std::cos(j.cam.heading) * std::cos(j.cam.pitch), v.fwd[2] = std::sin(j.cam.pitch);
        v.dt = float(1 / kFps), v.time = 20 + t;
        j.particles.begin(v);
        fx.update(all, v, j.particles, [](int n) { return uint32_t(n + 1); }, [&](uint32_t r, float c[3]) { glow.color(esm, r, float(take.hour), c); });
        j.particles.finish();
        for (Extra& e : extras) {
            const auto& tr = *e.track;
            auto b = std::lower_bound(tr.begin(), tr.end(), t, [](const auto& s, double x) { return s.first < x; });
            if (b == tr.end()) b = tr.end() - 1;
            const auto a = b == tr.begin() ? b : b - 1;
            const float x = b->first > a->first ? float(std::clamp((t - a->first) / (b->first - a->first), 0.0, 1.0)) : 1.0f;
            float at[3];
            for (int k = 0; k < 3; ++k) at[k] = a->second.pos[k] + (b->second.pos[k] - a->second.pos[k]) * x;
            const float way2 = a->second.yaw + std::remainder(b->second.yaw - a->second.yaw, 6.2831853f) * x;
            const bool walks = b->second.action == f3net::ActorState::Walk || b->second.action == f3net::ActorState::Run;
            const float speed = b->first > a->first ? std::hypot(b->second.pos[0] - a->second.pos[0], b->second.pos[1] - a->second.pos[1]) / float(b->first - a->first) : 0;
            e.blend = std::clamp(e.blend + (walks && speed > 5 ? 1.0f : -1.0f) / float(kFps) / 0.25f, 0.0f, 1.0f);
            const bool shown = std::hypot(at[0] - j.cam.pos[0], at[1] - j.cam.pos[1]) < 5000;
            if (e.walk && e.walkSpeed > 1) e.walked += speed / e.walkSpeed / float(kFps);
            if (!shown || i < start) continue;
            const ActorRig& rig = all.rigs[size_t(e.rig)];
            rigWorld(rig, float(20 + t) + e.phase, still);
            if (e.walk && e.blend > 0) {
                ActorRig go = rig;
                go.anim = e.walk;
                const int root = rig.skeleton->findNode("Bip01");
                rigWorld(go, e.walked, stride);
                const float off[2] = {root < 0 ? 0 : stride[size_t(root)].t[0] - still[size_t(root)].t[0], root < 0 ? 0 : stride[size_t(root)].t[1] - still[size_t(root)].t[1]};
                for (size_t n = 0; n < still.size(); ++n) {
                    for (int k = 0; k < 9; ++k) still[n].r[k] += (stride[n].r[k] - still[n].r[k]) * e.blend;
                    for (int k = 0; k < 3; ++k) still[n].t[k] += (stride[n].t[k] - (k < 2 ? off[k] : 0) - still[n].t[k]) * e.blend;
                }
            }
            const float c = std::cos(way2) * e.scale, s = std::sin(way2) * e.scale;
            const float m[16] = {c, -s, 0, 0, s, c, 0, 0, 0, 0, e.scale, 0, at[0], at[1], at[2], 1};
            NifModel posed;
            std::vector<int> tex;
            const NifModel& src = all.models[size_t(e.model)];
            for (size_t n = 0; n < src.shapes.size(); ++n) {
                posed.shapes.push_back(src.shapes[n]);
                skinned(posed.shapes.back(), still, m);
                tex.push_back(all.shapeTexture[size_t(e.model)][n]);
            }
            addPosed(j.people, std::move(posed), std::move(tex), at);
        }
        if (i < start) continue;
        {
            NifModel posed;
            std::vector<int> tex;
            auto add = [&](const NifShape& s, int own) { posed.shapes.push_back(s), tex.push_back(own < 0 ? -1 : d.tex[size_t(own)]); };
            for (size_t n = 0; n < d.b.model.shapes.size(); ++n) {
                if (!d.b.visible[n] && !d.b.headShape[n]) continue;
                add(d.b.model.shapes[n], d.b.shapeTexture[n]);
                skinned(posed.shapes.back(), bones, nullptr);
            }
            if (p.armed && d.b.hasWeapon())
                for (size_t n = 0; n < d.b.weapon.shapes.size(); ++n) add(d.b.weapon.shapes[n], d.b.weaponTexture[n]), moved(posed.shapes.back(), bones[size_t(d.b.weaponBone)]);
            const float at[3] = {p.eye[0], p.eye[1], p.feetZ};
            addPosed(j.people, std::move(posed), std::move(tex), at);
        }
        const float mid[3] = {path[0][fi], path[1][fi], path[2][fi]};
        if (!sunMap || sunAt.stale(mid, sky.state().sunDir)) {
            sunAt.aim(mid, sky.state().sunDir);
            sunMap = std::make_shared<SunDepth>();
            sunMap->build(sunAt, all, images);
        }
        j.sun = sunMap;
        j.own = std::make_shared<SunDepth>();
        j.people.textures = all.textures;
        j.own->build(sunAt, j.people, images);
        j.fx = std::make_shared<SceneFx>(fx);
        jobs.push_back(std::move(j));
        if (jobs.size() < 8 && i + 1 < end) continue;
        std::vector<std::thread> crew;
        for (Job& w : jobs)
            crew.emplace_back([&] {
                PreviewFx f{w.fx.get(), &w.particles};
                f.burst = &w.people;
                f.shared = true;
                setPreviewFx(&f), setPreviewSun(w.sun.get(), w.own.get()), movieInto(&w.rgb);
                renderPreview(all, images, w.cam, W * 2, H * 2, "");
                setPreviewFx(nullptr), setPreviewSun(nullptr), movieInto(nullptr);
            });
        for (auto& c : crew) c.join();
        for (Job& w : jobs)
            if (one) writePng(out, W, H, w.rgb);
            else if (std::fwrite(w.rgb.data(), 1, w.rgb.size(), pipe) != w.rgb.size()) return std::puts("ffmpeg se ha parado"), 1;
        jobs.clear();
        if (one || i / 8 % 8 == 0 || i + 1 == end) std::printf("%d de %d, %.2f s por fotograma\n", i + 1 - start, end - start, (secs() - drawn) / (i + 1 - start)), std::fflush(stdout);
    }
    if (pipe && _pclose(pipe) != 0) return std::puts("ffmpeg ha fallado"), 1;
    std::printf("%s (%.0f s)\n", out.c_str(), secs());
    return 0;
}
