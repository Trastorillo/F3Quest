// La última nevada del Yermo: el 1 de enero nieva en todo el Yermo Capital (también en Megaton y en Washington, que son mundos
// aparte). Efecto local. No cambia el clima que consultan las misiones ni se guarda en la partida.
#pragma once
#include "data/esm.h"
#include "world/fx.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <ctime>
#include <functional>
#include <unordered_map>

namespace f3 {
// Si es Año Nuevo (o se ha encendido en Port Dev), para lo que se monta en los hilos de carga. Lo pone NewYear::check
inline std::atomic<bool> newYearSeason{false};

struct NewYear {
    enum Mode { Auto, On, Off } mode = Auto;
    static constexpr uint32_t wasteland = 0x3c;
    bool enabled = false, announced = false;  // enabled: nieva donde está el jugador
    static constexpr const char* kTitle = "VAULT-TEC - SPECIAL BROADCAST";
    static constexpr const char* kText = "Happy New Year, Wastelander!\nSnow has returned to the Capital Wasteland.\n\nVault-Tec reminds you that white does not "
                                         "necessarily mean radiation-free.\nPlease refrain from eating the snow.";
    // Si es Año Nuevo, se esté donde se esté (también bajo techo)
    bool season(const std::tm& day) const { return mode == On || (mode == Auto && day.tm_mon == 0 && day.tm_mday == 1); }
    bool season() const { return season(local); }
    // El Yermo y los mundos que cuelgan de él (WNAM). Los de las ampliaciones y Tranquility Lane, no
    bool snowsIn(const EsmFile& esm, uint32_t world) {
        if (const auto it = known.find(world); it != known.end()) return it->second;
        uint32_t w = world;
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        for (int depth = 0; depth < 4 && w && w != wasteland; ++depth) {
            const Record* r = esm.byFormId(w);
            w = 0;
            if (r && r->type == fourcc("WRLD") && esm.subRecords(*r, subs, scratch))
                for (const SubRecord& s : subs)
                    if (s.type == fourcc("WNAM") && s.size >= 4) w = uint32_t(s.data[0]) | uint32_t(s.data[1]) << 8 | uint32_t(s.data[2]) << 16 | uint32_t(s.data[3]) << 24;
        }
        return known[world] = w == wasteland;
    }
    // outside: está al aire libre en uno de esos mundos
    void check(bool outside, std::time_t now) {
        if (now != checked) {
            checked = now;
#ifdef _WIN32
            localtime_s(&local, &now);
#else
            localtime_r(&now, &local);
#endif
        }
        enabled = outside && season();
        newYearSeason = season();
        if (!enabled) started = false, outsideFor = 0;
        if (!season()) announced = false;
    }
    void cycle() { mode = Mode((int(mode) + 1) % 3); }
    const char* label() const { return mode == Auto ? "AUTO" : mode == On ? "ON" : "OFF"; }

    static Image texture() {
        Image im;
        im.width = im.height = 32;
        im.rgba.resize(32*32*4, 255);
        for (int i = 0; i < 1024; ++i) {
            float x = (i%32 - 15.5f)/15.5f, y = (i/32 - 15.5f)/15.5f;
            float a = std::clamp(1.25f - 1.65f*(x*x + y*y), 0.f, 1.f);
            im.rgba[4*i+3] = uint8_t(255*a*a);
        }
        return im;
    }

    // El mensaje sale una vez, a los tres segundos de estar fuera. calm: no hay menús ni nada a medias
    bool wantsToTell(float dt, bool calm) {
        if (!enabled || announced) return false;
        outsideFor = calm ? outsideFor + dt : 0;
        return outsideFor > 3;
    }

    // Una sola tanda para ambos ojos. Los copos mantienen su sitio al andar y al girar.
    // top: lo más alto que hay en ese punto entre z1 y z0 (techo, pasarela o suelo); false si nada. Se pregunta por unas pocas
    // casillas en cada fotograma, y los copos que quedan por debajo no se ven
    using Top = std::function<bool(float x, float y, float z1, float z0, float& z)>;
    static constexpr int kFlakes = 1100, kSide = 20, kNew = 48, kAgain = 6;
    static constexpr float kWide = 960, kTall = 600, kTile = kWide / kSide;
    void draw(const FxView& v, FxFrame& frame, uint32_t tex, float load, float scale, const Top& top, float sun) {
        if (!enabled || !tex) return;
        const float dt = std::clamp(v.dt, 0.f, 0.1f);
        // Con la GPU apurada, menos
        const float target = load > .94f || scale < .85f ? 300.f : load > .82f || scale < .98f ? 600.f : float(kFlakes);
        if (!started) {
            for (auto& f : flakes) {
                f.x = v.eye[0] + (rnd()-.5f)*kWide;
                f.y = v.eye[1] + (rnd()-.5f)*kWide;
                f.z = v.eye[2] + (rnd()-.5f)*kTall;
                f.speed = 34 + rnd()*51;
                f.size = .65f + rnd()*1.25f;
                f.phase = rnd()*6.283185f;
            }
            for (Tile& t : tiles) t.known = false;
            started = true;
            amount = target;
        }
        amount += std::clamp(target-amount, -900*dt, 180*dt);
        look(v, top);
        FxBatch batch;
        batch.texture = tex;
        batch.firstQuad = uint32_t(frame.vertices.size()/4);
        const int room = std::min({frame.budget, kFxMaxParticles-frame.particles, kFxMaxQuads-int(batch.firstQuad)});
        const float light = .51f + .49f*std::clamp(sun, 0.f, 1.f);
        const uint8_t tone[3] = {uint8_t(234*light), uint8_t(243*light), uint8_t(255*light)};
        for (int i = 0; i < kFlakes; ++i) {
            Flake& f = flakes[i];
            f.phase += dt*1.35f;
            if (f.phase >= 6.283185f) f.phase -= 6.283185f;
            f.x += dt*(v.wind[0]*.32f + 10*std::sin(f.phase));
            f.y += dt*(v.wind[1]*.32f + 5*std::cos(f.phase));
            f.z -= dt*f.speed;
            const float blend = std::clamp((amount-float(i))/12.f,0.f,1.f);
            const float x = wrap(f.x,v.eye[0],kWide), y = wrap(f.y,v.eye[1],kWide), z = wrap(f.z,v.eye[2],kTall);
            if (blend <= 0 || int(batch.quads) >= room) continue;
            const float d2 = x*x+y*y+z*z;
            if (d2 < 48*48 || d2 > 480*480 || x*v.fwd[0]+y*v.fwd[1]+z*v.fwd[2] < 0) continue;
            const Tile& t = tiles[tileAt(cellOf(f.x), cellOf(f.y))];
            if (!t.known || f.z < t.z) continue;
            const float d = std::sqrt(d2);
            const float fade = std::clamp(std::min({(d-48)/68,(480-d)/120,(kTall/2-std::abs(z))/65,(f.z-t.z)/12}),0.f,1.f);
            const int alpha = int(214*fade*blend);
            if (alpha < 3) continue;
            const float h = std::sqrt(x*x+y*y);
            const float rx = h > .01f ? y/h : 1, ry = h > .01f ? -x/h : 0;
            const float ux = ry*z/d, uy = -rx*z/d, uz = h/d;
            for (int q=0;q<4;++q) {
                const float u = q==1 || q==2 ? 1.f : 0.f, v0 = q>=2 ? 1.f : 0.f;
                const float a = (2*u-1)*f.size, b = (2*v0-1)*f.size;
                frame.vertices.push_back({{x+a*rx+b*ux,y+a*ry+b*uy,z+b*uz},{u,v0},{tone[0],tone[1],tone[2],uint8_t(alpha)}});
            }
            ++batch.quads;
        }
        if (batch.quads) {
            frame.batches.push_back(batch);
            frame.particles += int(batch.quads);
            frame.budget -= int(batch.quads);
            ++frame.systems;
        }
    }

private:
    struct Flake { float x,y,z,speed,size,phase; } flakes[kFlakes]{};
    // Lo que tapa el cielo alrededor del jugador, en casillas de 70 cm fijas en el mundo
    struct Tile { int x = 0, y = 0; float z = 0; bool known = false; } tiles[kSide * kSide];
    static int cellOf(float x) { return int(std::floor(x / kTile)); }
    static int tileAt(int x, int y) { return ((x % kSide) + kSide) % kSide + (((y % kSide) + kSide) % kSide) * kSide; }
    void ask(Tile& t, int x, int y, const FxView& v, const Top& top) {
        t.x = x, t.y = y, t.known = true;
        if (!top((float(x) + .5f) * kTile, (float(y) + .5f) * kTile, v.eye[2] + 900, v.eye[2] - kTall / 2, t.z)) t.z = -1e9f;
    }
    void look(const FxView& v, const Top& top) {
        const int cx = cellOf(v.eye[0] - kWide / 2), cy = cellOf(v.eye[1] - kWide / 2);
        int fresh = 0;
        for (int j = 0; j < kSide; ++j)
            for (int i = 0; i < kSide; ++i) {
                Tile& t = tiles[tileAt(cx + i, cy + j)];
                if (t.known && t.x == cx + i && t.y == cy + j) continue;
                t.known = false;
                if (fresh++ < kNew) ask(t, cx + i, cy + j, v, top);
            }
        // Las demás se repasan poco a poco: puertas que se abren, o el jugador que sube y baja
        for (int k = 0; k < kAgain && !fresh; ++k) {
            next = (next + 1) % (kSide * kSide);
            Tile& t = tiles[next];
            if (t.known) ask(t, t.x, t.y, v, top);
        }
    }
    std::unordered_map<uint32_t, bool> known;
    bool started = false;
    int next = 0;
    float outsideFor = 0;
    std::time_t checked = -1;
    std::tm local{};
    float amount = 0;
    uint32_t seed = 17391;
    float rnd() { seed = seed*1664525u+1013904223u; return float(seed>>8)/16777216.f; }
    static float wrap(float& value, float eye, float width) {
        const float d = value-eye;
        if (std::abs(d) > width*.5f) value -= width*std::floor(d/width+.5f);
        return value-eye;
    }
};
}  // namespace f3
