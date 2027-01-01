#include "preview.h"

#include "world/actor.h"
#include "world/collision.h"
#include "world/fx.h"
#include "world/sun_shadow.h"
#include "world/ground_shadow.h"
#include "world/halo.h"
#include "world/lighting.h"
#include "world/relief.h"
#include "world/spot.h"
#include "world/weather.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace f3 {
namespace {

// ------------------------------------------------------------------ color
float toLinear(uint8_t c) { return std::pow(c / 255.0f, 2.2f); }
uint8_t toSrgb(float c) {
    c = c < 0 ? 0 : c > 1 ? 1 : c;
    return uint8_t(std::pow(c, 1 / 2.2f) * 255.0f + 0.5f);
}

struct LinearImage {
    int w = 0, h = 0;
    std::vector<float> px;  // rgba lineal (alfa sin convertir)
};

float blendF(uint8_t f, const float* src, const float* dst, int ch) {
    switch (f) {
        case 0: return 1;
        case 1: return 0;
        case 2: return src[ch];
        case 3: return 1 - src[ch];
        case 4: return dst[ch];
        case 5: return 1 - dst[ch];
        case 6: return src[3];
        case 7: return 1 - src[3];
        case 8: return dst[3];
        case 9: return 1 - dst[3];
        default: return 1;
    }
}

struct V {  // vértice en espacio de cámara
    float x, y, z;
    float u, v;
    float c[4];
    float n[3];  // normal en el mundo
    float lit[3];  // luz del vértice (lineal; solo en el exterior)
    float w[3];    // posición en el mundo (los interiores se iluminan por píxel)
    float t[3];    // tangente en el mundo (relieve)
};

const SkyState* gSky = nullptr;
const PreviewWater* gWater = nullptr;
thread_local const PreviewFx* gFx = nullptr;
bool gGlow = true;
bool gOldHair = false;
enum Pass { kOpaque, kCutPass, kHairCorePass, kHairEdgePass, kBlend, kPasses };  // el orden de drawScene (android/main.cpp)

}  // namespace

void setPreviewSky(const SkyState* sky) { gSky = sky; }
static thread_local const SunDepth* gSun = nullptr;
static thread_local const SunDepth* gSunToo = nullptr;
void setPreviewSun(const SunDepth* sun, const SunDepth* people) { gSun = sun, gSunToo = people; }
static float sunSeen(const float w[3], const float n[3], float far) {
    const float s = gSun->seen(w, n, far);
    return gSunToo && s > 0 ? std::min(s, gSunToo->seen(w, n, far)) : s;
}

static thread_local std::vector<uint8_t>* gInto = nullptr;
void movieInto(std::vector<uint8_t>* out) { gInto = out; }
static std::vector<std::vector<Image>> gMips;  // por textura: la mitad cada vez
static float gLinear[256];
void movieTextures(const std::vector<Image>& images) {
    for (int i = 0; i < 256; ++i) gLinear[i] = toLinear(uint8_t(i));
    gMips.assign(images.size(), {});
    for (size_t i = 0; i < images.size(); ++i) {
        if (images[i].width <= 0) continue;
        gMips[i].push_back(images[i]);
        while (gMips[i].back().width > 4 && gMips[i].back().height > 4) {
            const Image& a = gMips[i].back();
            Image b;
            b.width = a.width / 2, b.height = a.height / 2;
            b.rgba.resize(size_t(b.width) * size_t(b.height) * 4);
            for (int y = 0; y < b.height; ++y)
                for (int x = 0; x < b.width; ++x)
                    for (int k = 0; k < 4; ++k) {
                        const size_t p = (size_t(y) * 2 * size_t(a.width) + size_t(x) * 2) * 4 + size_t(k), down = size_t(a.width) * 4;
                        b.rgba[(size_t(y) * size_t(b.width) + size_t(x)) * 4 + size_t(k)] = uint8_t((a.rgba[p] + a.rgba[p + 4] + a.rgba[p + down] + a.rgba[p + down + 4] + 2) / 4);
                    }
            gMips[i].push_back(std::move(b));
        }
    }
}
static void sampleMips(const std::vector<Image>& m, float u, float v, float lod, float c[4]) {
    lod = std::clamp(lod, 0.0f, float(m.size() - 1));
    const int l0 = int(lod);
    const float mix = lod - float(l0);
    c[0] = c[1] = c[2] = c[3] = 0;
    for (int l = l0; l <= l0 + (mix > 0.02f ? 1 : 0); ++l) {
        const Image& i = m[size_t(l)];
        const float fu = u * float(i.width) - 0.5f, fv = v * float(i.height) - 0.5f, x0 = std::floor(fu), y0 = std::floor(fv), ax = fu - x0, ay = fv - y0, part = mix <= 0.02f ? 1 : l == l0 ? 1 - mix : mix;
        for (int j = 0; j < 4; ++j) {
            const int x = ((int(x0) + (j & 1)) % i.width + i.width) % i.width, y = ((int(y0) + (j >> 1)) % i.height + i.height) % i.height;
            const float w = part * (j & 1 ? ax : 1 - ax) * (j >> 1 ? ay : 1 - ay);
            const uint8_t* p = &i.rgba[(size_t(y) * size_t(i.width) + size_t(x)) * 4];
            for (int q = 0; q < 3; ++q) c[q] += w * gLinear[p[q]];
            c[3] += w * float(p[3]) / 255.0f;
        }
    }
}
void setPreviewWater(const PreviewWater* water) { gWater = water; }
void setPreviewGlow(bool on) { gGlow = on; }
static const PreviewMirrors* gMirrors = nullptr;
void setPreviewMirrors(const PreviewMirrors* m) { gMirrors = m; }
void PreviewMirrors::load(const GameData& data, const std::vector<NifModel>& models) {
    std::vector<uint8_t> b;
    for (const NifModel& m : models)
        for (const NifShape& s : m.shapes) {
            if (s.mirror.empty()) continue;
            if (Cube c; !cubes.count(s.mirror) && data.read(s.mirror, b) && decodeCube(b.data(), b.size(), c.face)) cubes[s.mirror] = c;
            if (Image im; !s.mirrorMask.empty() && !masks.count(s.mirrorMask) && data.read(s.mirrorMask, b) && decodeDds(b.data(), b.size(), im, 256)) masks[s.mirrorMask] = im;
        }
}
void setPreviewOldHair(bool on) { gOldHair = on; }
void setPreviewFx(const PreviewFx* fx) { gFx = fx; }

// Los focos de fuera, como withLamp en las gafas (android/spot_gl.h): se suman en gamma a una luz que ya va en lineal
static void skySpots(const SpotLight* const* spots, int count, const float world[3], const float n[3], float lit[3]) {
    float more[3] = {0, 0, 0};
    for (int i = 0; i < count; ++i) addSpot(*spots[i], world, n, 1, more);
    if (more[0] + more[1] + more[2] <= 0) return;
    for (int k = 0; k < 3; ++k) lit[k] = std::max(lit[k], std::pow(std::min(std::pow(std::max(lit[k], 0.0f), 1 / 2.2f) + more[k], 1.6f), 2.2f));
}

void simulateShadows(const CellScene& scene, const PreviewCamera& cam, const SkyState* sky, std::vector<Image>& images, FxFrame& marks,
                     const std::function<bool(float x, float y, float& z)>& land) {
    CollisionWorld cw;
    cw.build(scene);
    FxView v;
    std::memcpy(v.eye, cam.pos, sizeof(v.eye));
    v.fwd[0] = std::sin(cam.heading) * std::cos(cam.pitch), v.fwd[1] = std::cos(cam.heading) * std::cos(cam.pitch), v.fwd[2] = std::sin(cam.pitch);
    GroundShadows g;
    g.land = land;
    if (std::getenv("F3_SOMBRAS")) g.trace = [](const CellScene& s, int i, const float* at, float a, float b, float h) { const int m = s.placements[size_t(i)].model; std::printf("  sombra %s en (%.0f %.0f %.0f) %.0f x %.0f, alto %.0f\n", size_t(m) < s.modelKeys.size() ? s.modelKeys[size_t(m)].c_str() : "?", at[0], at[1], at[2], a * 2, b * 2, h); };
    std::vector<NifXform> world;
    const float sunlight = sky ? shadowSun(*sky) : 0;
    double first = 0, sum = 0, top = 0;
    int asked = 0;
    for (int i = 0; i < 120; ++i) {
        const auto t0 = std::chrono::steady_clock::now();
        g.begin(v, sky ? sky->sunDir : nullptr, sunlight);
        for (size_t pi = 0; i == 0 && pi < scene.placements.size(); ++pi) {
            const Placement& p = scene.placements[pi];
            const int ri = p.actor && size_t(p.model) < scene.modelRig.size() ? scene.modelRig[size_t(p.model)] : -1;
            if (ri < 0) continue;
            rigWorld(scene.rigs[size_t(ri)], p.animPhase, world);
            g.pose(scene, int(pi), *scene.rigs[size_t(ri)].skeleton, world);
        }
        g.add(scene);
        if (sky && gSun) g.sunAt = [](const float at[3]) { const float up[3] = {0, 0, 1}, a[3] = {at[0], at[1], at[2] + 4}; return gSun->seen(a, up); };
        g.build(marks, uint32_t(images.size() + 1), [&](float x, float y, float t, float b, float& z) { return cw.groundHeight(x, y, t, b, z); });
        asked += g.asked;
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        if (!i) first = ms;
        else { if (i >= 60) sum += ms; top = std::max(top, ms); }
    }
    images.push_back(GroundShadows::atlas());
    std::printf("sombras: %d cosas y %d personajes, %zu cuadrados, %d veces buscando el suelo; %.2f ms el primero, luego %.3f de media y %.2f como mucho\n", g.objects, g.actors,
                marks.vertices.size() / 4, asked, first, sum / 60, top);
}

void simulateHalos(const CellScene& scene, const PreviewCamera& cam, const SkyState* sky, const SceneFx& fx, std::vector<Image>& images, FxFrame& frame) {
    CollisionWorld cw;
    cw.build(scene);
    FxView v;
    std::memcpy(v.eye, cam.pos, sizeof(v.eye));
    v.fwd[0] = std::sin(cam.heading) * std::cos(cam.pitch), v.fwd[1] = std::cos(cam.heading) * std::cos(cam.pitch), v.fwd[2] = std::sin(cam.pitch);
    v.dt = 1.0f / 72;
    Halos h;
    FxFrame own;
    double sum = 0;
    for (int i = 0; i < 180; ++i) {
        const auto t0 = std::chrono::steady_clock::now();
        h.begin(v);
        h.add(scene, fx, sky ? Halos::daylight(*sky) : cam.emissiveMult);
        h.build(own, uint32_t(images.size() + 1), [&](const float* a, const float* d, float far) { CollisionWorld::RayHit hit; return cw.raycast(a, d, far, hit) ? hit.t : -1.0f; });
        sum += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    }
    images.push_back(Halos::texture());
    std::printf("resplandores: %zu en la celda, %d a la vista y %d puestos; %.3f ms de media\n", scene.halos.size(), h.found, h.shown, sum / 180);
    if (std::getenv("F3_HALOS"))
        for (size_t m = 0; m < scene.models.size(); ++m)
            for (const NifShape& s : scene.models[m].shapes) {
                const float e = std::max({s.emissive[0], s.emissive[1], s.emissive[2]});
                float lo = 1e9f, hi = -1e9f;
                for (float x : s.positions) lo = std::min(lo, x), hi = std::max(hi, x);
                if (e > 0.05f || s.unlit || s.externalEmit || !s.glow.empty())
                    std::printf("  emite %s %s luz %.2f%s%s%s%s, %.0f, brillo %s, color %s\n", m < scene.modelKeys.size() ? scene.modelKeys[m].c_str() : "?", s.name.c_str(), e, s.unlit ? " sin luz" : "", s.alphaBlend ? " mezcla" : "", s.alphaTest ? " recorte" : "", s.externalEmit ? " de fuera" : "", hi - lo, s.glow.c_str(), s.diffuse.c_str());
            }
    if (std::getenv("F3_HALOS"))
        for (const Halo& o : scene.halos) {
            const Placement& p = scene.placements[size_t(o.placement)];
            float at[3];
            for (int k = 0; k < 3; ++k) at[k] = p.m[k] * o.at[0] + p.m[4 + k] * o.at[1] + p.m[8 + k] * o.at[2] + p.m[12 + k];
            std::printf("  halo %s forma %d en (%.0f %.0f %.0f) radio %.0f fuerza %.2f color %.2f %.2f %.2f luz %.2f%s%s\n", size_t(p.model) < scene.modelKeys.size() ? scene.modelKeys[size_t(p.model)].c_str() : "?", o.shape,
                        at[0], at[1], at[2], o.radius, o.strength, o.color[0], o.color[1], o.color[2], std::max({o.emissive[0], o.emissive[1], o.emissive[2]}), o.lit ? "" : " sin luz", o.flat ? " de frente" : "");
        }
    const uint32_t first = uint32_t(frame.vertices.size() / 4);
    frame.vertices.insert(frame.vertices.end(), own.vertices.begin(), own.vertices.end());
    for (FxBatch b : own.batches) b.firstQuad += first, frame.batches.push_back(b);
}

double simulateFx(const CellScene& scene, const PreviewCamera& cam, double seconds, const EsmFile* esm, float hour, SceneFx& fx,
                  FxFrame& frame, double* maxMs) {
    FxView v;
    std::memcpy(v.eye, cam.pos, sizeof(v.eye));
    v.fwd[0] = std::sin(cam.heading) * std::cos(cam.pitch), v.fwd[1] = std::cos(cam.heading) * std::cos(cam.pitch), v.fwd[2] = std::sin(cam.pitch);
    v.dt = 1.0f / 72;
    RegionLight region;
    double sum = 0, top = 0;
    int n = 0;
    const int total = std::max(1, int(seconds * 72)), from = total / 2;
    for (int i = 0; i < total; ++i) {
        const auto t0 = std::chrono::steady_clock::now();
        v.time = i / 72.0;
        frame.begin(v);
        fx.update(scene, v, frame, [](int t) { return uint32_t(t + 1); },
                  [&](uint32_t r, float out[3]) { if (esm) region.color(*esm, r, hour, out); });
        frame.finish();
        if (i < from) continue;  // sin contar la puesta en marcha
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        sum += ms, top = std::max(top, ms), ++n;
    }
    if (maxMs) *maxMs = top;
    return n ? sum / n : 0;
}

static const std::vector<PreviewQuad>* gQuads = nullptr;
void setPreviewQuads(const std::vector<PreviewQuad>* quads) { gQuads = quads; }

// F3_SUAVE=1: texturas suavizadas, como en las gafas. F3_SIN_GRANO=1: sin el grano de cerca
static const bool gSmooth = std::getenv("F3_SUAVE") != nullptr, gDetail = std::getenv("F3_SIN_GRANO") == nullptr;

// F3_PUNTO=x,y: escribe todo lo que se pinta en ese punto de la imagen, en orden (para lo transparente mal ordenado o de más)
static bool tracePoint(int x, int y) {
    static const char* at = std::getenv("F3_PUNTO");
    static int px = -1, py = -1;
    if (static const bool read = at && std::sscanf(at, "%d,%d", &px, &py) == 2; !read) return false;
    return x == px && y == py;
}
static bool traceOwn(const CellScene& scene, const Placement& p) { return !scene.placements.empty() && &p >= scene.placements.data() && &p < scene.placements.data() + scene.placements.size(); }
static const char* traceName(const CellScene& scene, const Placement& p) {
    return traceOwn(scene, p) && size_t(p.model) < scene.modelKeys.size() ? scene.modelKeys[size_t(p.model)].c_str() : "efecto";
}
static int traceShape(const CellScene& scene, const Placement& p, const NifShape& s) { return traceOwn(scene, p) ? int(&s - scene.models[size_t(p.model)].shapes.data()) : -1; }

bool renderPreview(const CellScene& scene, const std::vector<Image>& images, const PreviewCamera& cam, int W, int H,
                   const std::string& pngPath) {
    // Texturas a lineal
    const bool movie = gInto && gMips.size() == images.size();
    const size_t own = images.size(), more = gFx && gFx->burstImages ? gFx->burstImages->size() : 0;
    std::vector<LinearImage> tex(own + more);
    for (size_t i = 0; i < tex.size(); ++i) {
        const Image& im = i < own ? images[i] : (*gFx->burstImages)[i - own];
        tex[i].w = im.width;
        tex[i].h = im.height;
        if (movie) continue;
        tex[i].px.resize(im.rgba.size());
        for (size_t k = 0; k < im.rgba.size(); ++k)
            tex[i].px[k] = (k % 4 == 3) ? im.rgba[k] / 255.0f : toLinear(im.rgba[k]);
    }

    std::unordered_map<std::string, const LinearImage*> byPath;  // para los mapas de brillo
    if (gGlow)
        for (size_t i = 0; i < tex.size() && i < scene.textures.size(); ++i)
            if (tex[i].w > 0) byPath.emplace(scene.textures[i], &tex[i]);

    // Base de la cámara (mundo del juego, Z arriba)
    float sh = std::sin(cam.heading), ch = std::cos(cam.heading);
    float sp = std::sin(cam.pitch), cp = std::cos(cam.pitch);
    float fwd[3] = {sh * cp, ch * cp, sp};
    float right[3] = {ch, -sh, 0};
    float up[3] = {-sh * sp, -ch * sp, cp};
    float focal = (W * 0.5f) / std::tan(cam.fovDeg * 3.14159265f / 360.0f);
    const float nearZ = 3.0f;

    std::vector<float> color(size_t(W) * H * 4, 0.0f);
    for (size_t i = 0; i < color.size(); i += 4) { color[i] = color[i + 1] = color[i + 2] = 0.0006f; color[i + 3] = 1; }
    if (gSky)
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                float rx = (x + 0.5f - W * 0.5f) / focal, ry = (H * 0.5f - y - 0.5f) / focal, d[3];
                for (int k = 0; k < 3; ++k) d[k] = fwd[k] + right[k] * rx + up[k] * ry;
                float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                for (float& v : d) v /= l;
                skyColorAt(*gSky, d, &color[(size_t(y) * W + x) * 4]);
            }
    std::vector<float> depth(size_t(W) * H, 1e30f);
    static const bool old = std::getenv("F3_SIN_CALCAS") != nullptr;  // como antes, para comparar
    std::vector<uint8_t> perPoint(depth.size(), 0);  // cuántos focos se calculan en cada punto

    // Agua: entre lo opaco y lo transparente, como en las gafas. Cada píxel corta su rayo con el triángulo.
    auto drawWater = [&] {
        float sky[kWaterSky][3];
        if (gSky) waterSky(*gSky, sky);
        for (size_t si = 0; si < gWater->surfaces.size(); ++si) {
            const WaterSurface& s = gWater->surfaces[si];
            const WaterWaves& ww = gWater->waves[si];
            float scroll[2][2], swell[2], air[4];
            waterSwell(*s.look, gWater->time, swell), waterHighScroll(*s.look, gWater->time, air);
            float heave[kHeaves][3];
            for (int i = 0; i < kHeaves; ++i) waterHeave(i, gWater->time, heave[i]);
            const bool made = gWater->bank || !gSky;  // las olas de waterPattern
            const float steep = made ? waterSteepness(*s.look) : 1.0f;
            for (int i = 0; i < 2; ++i) waterScroll(*s.look, i, gWater->time, scroll[i]);
            // Pendiente de una capa, bilineal
            auto wave = [&](int layer, float u, float v, float out[2]) {
                out[0] = out[1] = 0;
                if (ww.rgba.empty()) return;
                const float x = u * ww.size[0] - 0.5f, y = v * ww.size[1] - 0.5f, fx = std::floor(x), fy = std::floor(y);
                for (int j = 0; j < 2; ++j)
                    for (int i = 0; i < 2; ++i) {
                        int tx = (int(fx) + i) % ww.size[0], ty = (int(fy) + j) % ww.size[1];
                        if (tx < 0) tx += ww.size[0];
                        if (ty < 0) ty += ww.size[1];
                        const float k = (i ? x - fx : 1 - x + fx) * (j ? y - fy : 1 - y + fy);
                        const uint8_t* p = &ww.rgba[(size_t(ty) * ww.size[0] + tx) * 4 + layer * 2];
                        for (int q = 0; q < 2; ++q) out[q] += (p[q] - 128) / 127.0f * ww.range * k;
                    }
            };
            for (size_t t = 0; t + 2 < s.indices.size(); t += 3) {
                const float* P[3];
                float moved[3][4];
                float lx = 1e30f, hx = -1e30f, ly = 1e30f, hy = -1e30f;
                int behind = 0;
                for (int i = 0; i < 3; ++i) {
                    P[i] = &s.vertices[size_t(s.indices[t + i]) * 4];
                    if (gWater->bank) {
                        float unused[2];
                        const float away = std::hypot(P[i][0] - cam.pos[0], P[i][1] - cam.pos[1]);
                        std::copy(P[i], P[i] + 4, moved[i]);
                        moved[i][2] += waterRise(heave, P[i][0], P[i][1], P[i][3], away, unused);
                        P[i] = moved[i];
                    }
                    float d[3], c[3] = {0, 0, 0};
                    for (int k = 0; k < 3; ++k) d[k] = P[i][k] - cam.pos[k];
                    for (int k = 0; k < 3; ++k) c[0] += d[k] * right[k], c[1] += d[k] * up[k], c[2] += d[k] * fwd[k];
                    if (c[2] < nearZ) { ++behind; continue; }
                    const float X = W * 0.5f + c[0] / c[2] * focal, Y = H * 0.5f - c[1] / c[2] * focal;
                    lx = std::min(lx, X); hx = std::max(hx, X); ly = std::min(ly, Y); hy = std::max(hy, Y);
                }
                if (behind == 3) continue;
                if (behind) lx = ly = 0, hx = float(W), hy = float(H);  // corta el plano cercano: toda la pantalla
                const float e1[3] = {P[1][0] - P[0][0], P[1][1] - P[0][1], P[1][2] - P[0][2]};
                const float e2[3] = {P[2][0] - P[0][0], P[2][1] - P[0][1], P[2][2] - P[0][2]};
                const float o[3] = {cam.pos[0] - P[0][0], cam.pos[1] - P[0][1], cam.pos[2] - P[0][2]};
                const float q[3] = {o[1] * e1[2] - o[2] * e1[1], o[2] * e1[0] - o[0] * e1[2], o[0] * e1[1] - o[1] * e1[0]};
                for (int y = std::max(0, int(ly)); y <= std::min(H - 1, int(hy) + 1); ++y)
                    for (int x = std::max(0, int(lx)); x <= std::min(W - 1, int(hx) + 1); ++x) {
                        const float rx = (x + 0.5f - W * 0.5f) / focal, ry = (H * 0.5f - y - 0.5f) / focal;
                        float d[3];
                        for (int k = 0; k < 3; ++k) d[k] = fwd[k] + right[k] * rx + up[k] * ry;
                        const float h[3] = {d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2], d[0] * e2[1] - d[1] * e2[0]};
                        const float det = e1[0] * h[0] + e1[1] * h[1] + e1[2] * h[2];
                        if (std::fabs(det) < 1e-9f) continue;
                        const float b1 = (o[0] * h[0] + o[1] * h[1] + o[2] * h[2]) / det;
                        const float b2 = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) / det;
                        const float z = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) / det;
                        if (b1 < 0 || b2 < 0 || b1 + b2 > 1 || z < nearZ || z >= depth[size_t(y) * W + x]) continue;
                        const float dw = P[0][3] + (P[1][3] - P[0][3]) * b1 + (P[2][3] - P[0][3]) * b2;
                        if (dw <= 0) continue;
                        if (const float* in = gWater->hole; s.far && cam.pos[0] + d[0] * z > in[0] && cam.pos[0] + d[0] * z < in[2] && cam.pos[1] + d[1] * z > in[1] && cam.pos[1] + d[1] * z < in[3]) continue;
                        float slope[10] = {}, toEye[3], c[3], through;
                        for (int i = 0; i < 2; ++i)
                        {
                            float uv[2];
                            waterLayerUv(*s.look, made ? i : 0, cam.pos[0] + d[0] * z, cam.pos[1] + d[1] * z, uv);
                            wave(i, uv[0] + scroll[i][0], uv[1] + scroll[i][1], slope + i * 2);
                        }
                        float wide[2];
                        waterSwellUv(*s.look, cam.pos[0] + d[0] * z, cam.pos[1] + d[1] * z, wide);
                        wave(0, wide[0] + swell[0], wide[1] + swell[1], slope + 4);
                        for (int i = 0; i < 6; ++i) slope[i] *= steep;
                        if (gWater->bank)
                            for (int i = 0; i < 2; ++i) {
                                float big[2];
                                wave(1 - i, wide[i] * kHighSize[i] + air[i * 2], wide[1 - i] * kHighSize[i] + air[i * 2 + 1], big);
                                slope[8] += big[0] * steep, slope[9] += big[1] * steep;
                            }
                        if (gWater->bank)
                            waterRise(heave, cam.pos[0] + d[0] * z, cam.pos[1] + d[1] * z, dw, std::hypot(d[0], d[1]) * z, slope + 6);
                        for (int k = 0; k < 3; ++k) toEye[k] = -d[k] * z;
                        const float at[3] = {cam.pos[0] + d[0] * z, cam.pos[1] + d[1] * z, cam.pos[2] + d[2] * z};
                        if (gSky) shadeWater(*s.look, *gSky, sky, slope, steep, dw, toEye, gWater->bank, c, through);
                        else shadeIndoorWater(scene, s, at, slope, dw, toEye, cam.exposure, c, through);
                        float* dst = &color[(size_t(y) * W + x) * 4];
                        for (int k = 0; k < 3; ++k) dst[k] = c[k] + dst[k] * through;
                        if (!gSky && s.murky) depth[size_t(y) * W + x] = z;
                    }
            }
        }
    };
    const std::vector<const SpotLight*> spotList = spotsOn(scene);
    struct Report {
        const std::vector<uint8_t>& n;
        size_t lamps;
        ~Report() {
            if (!lamps || gInto) return;
            size_t any = 0, sum = 0, many = 0;
            for (uint8_t c : n) any += c > 0, sum += c, many += c > 4;
            std::printf("focos encendidos: %zu; el %.0f %% de los puntos calcula alguno (%.2f de media por punto; con más de 4, el %.0f %%)\n", lamps, 100.0 * double(any) / double(n.size()), double(sum) / double(n.size()), 100.0 * double(many) / double(n.size()));
        }
    } report{perPoint, spotList.size()};
    for (int pass = 0; pass < kPasses; ++pass) {
        if (pass == kBlend && gWater) drawWater();
        auto drawShape = [&](const Placement& pl, const NifShape& s, const float* m, int ti, const FxShapeState* st) {
            const SpotLight* spots[kSpotsPerObject];
            const bool ground = gSky && pl.radius > 2000;  // el terreno, que en las gafas va por cuadrantes: aquí, por triángulos
            int spotCount = ground ? 0 : spotsNear(spotList, pl.center, pl.radius, spots);
            {
                const bool fxSurface = s.unlit && s.alphaBlend;  // haz, brillo o partícula
                const float shapeAlpha = st ? st->alpha : s.materialAlpha;
                const LinearImage* T = (ti >= 0 && tex[size_t(ti)].w > 0) ? &tex[size_t(ti)] : nullptr;
                const Image* R = nullptr;  // mapa de relieve
                if (!s.relief.empty() && s.tangents.size() == s.positions.size() / 3 * 4)
                    for (size_t i = 0; i < own && i < scene.textures.size(); ++i)
                        if (scene.textures[i] == s.relief && !images[i].rgba.empty()) { R = &images[i]; break; }
                const Cube* around = nullptr;  // lo que refleja
                const Image* mirrorMask = nullptr;
                if (gMirrors && R && !s.mirror.empty()) {
                    if (auto it = gMirrors->cubes.find(s.mirror); it != gMirrors->cubes.end()) around = &it->second;
                    if (auto it = gMirrors->masks.find(s.mirrorMask); it != gMirrors->masks.end()) mirrorMask = &it->second;
                }
                const LinearImage* G = nullptr;  // mapa de brillo
                if (!s.glow.empty())
                    if (auto g = byPath.find(s.glow); g != byPath.end()) G = g->second;
                bool doubleSided = s.doubleSided || (s.alphaBlend && (!s.hair || gOldHair) && (gSky || !s.cutSolid()) && !s.pane);  // el pelo trae sus dos caras hechas
                float alphaRef = s.alphaTest ? s.alphaRef / 255.0f : s.alphaBlend ? 0.004f : -1.0f;
                float alphaMax = 2;
                if (pass == kHairCorePass) alphaRef = std::max(alphaRef, kHairCore);
                if (pass == kHairEdgePass) alphaRef = std::max(alphaRef, 0.004f), alphaMax = std::max(alphaRef, kHairCore);

                size_t nv = s.positions.size() / 3;
                std::vector<V> cv(nv);
                for (size_t i = 0; i < nv; ++i) {
                    const float* p = &s.positions[i * 3];
                    float w[3];
                    for (int r = 0; r < 3; ++r) w[r] = m[r] * p[0] + m[4 + r] * p[1] + m[8 + r] * p[2] + m[12 + r];
                    float d[3] = {w[0] - cam.pos[0], w[1] - cam.pos[1], w[2] - cam.pos[2]};
                    V& o = cv[i];
                    o.x = d[0] * right[0] + d[1] * right[1] + d[2] * right[2];
                    o.y = d[0] * up[0] + d[1] * up[1] + d[2] * up[2];
                    o.z = d[0] * fwd[0] + d[1] * fwd[1] + d[2] * fwd[2];
                    o.u = s.uvs.empty() ? 0 : s.uvs[i * 2];
                    o.v = s.uvs.empty() ? 0 : s.uvs[i * 2 + 1];
                    if (st) {
                        const float u = o.u, v = o.v;
                        o.u = st->uvU[0] * u + st->uvU[1] * v + st->uvU[2];
                        o.v = st->uvV[0] * u + st->uvV[1] * v + st->uvV[2];
                    }
                    for (int k = 0; k < 4; ++k) o.c[k] = s.colors.empty() ? 1.0f : s.colors[i * 4 + k] / 255.0f;
                    float n[3] = {0, 0, 1};
                    if (!s.normals.empty()) std::memcpy(n, &s.normals[i * 3], 12);
                    float len = 0;
                    for (int r = 0; r < 3; ++r) {
                        o.n[r] = m[r] * n[0] + m[4 + r] * n[1] + m[8 + r] * n[2];
                        len += o.n[r] * o.n[r];
                    }
                    len = std::sqrt(len) + 1e-9f;
                    for (float& c : o.n) c /= len;
                    for (int r = 0; r < 3; ++r)
                        o.t[r] = R ? (m[r] * s.tangents[i * 4] + m[4 + r] * s.tangents[i * 4 + 1] + m[8 + r] * s.tangents[i * 4 + 2]) / 127.0f : 0.0f;
                    std::memcpy(o.w, w, sizeof(w));
                    if (s.hasFalloff) {
                        const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) + 1e-6f;
                        o.c[3] *= fxFalloff(s.falloff, (o.n[0] * d[0] + o.n[1] * d[1] + o.n[2] * d[2]) / l);
                    }
                    if (gSky) skyVertexLight(*gSky, o.n, o.lit);
                }

                const bool glass = pass == kBlend && s.glass();  // las caras de detrás, antes
                // Los trozos sueltos, de lejos a cerca (android/glass_gl.h)
                std::vector<NifShape::Part> pieces = pass == kBlend ? s.parts : std::vector<NifShape::Part>();
                std::stable_sort(pieces.begin(), pieces.end(), [&](const auto& a, const auto& b) { return glassFar2(a, m, cam.pos) > glassFar2(b, m, cam.pos); });
                if (pieces.empty()) pieces.push_back({0, uint32_t(s.indices.size()), {0, 0, 0}});
                for (const NifShape::Part& piece : pieces)
                for (int side = glass ? 0 : 1; side < 2; ++side)
                for (size_t t = piece.first; t + 2 < size_t(piece.first) + piece.count; t += 3) {
                    V tri[3] = {cv[s.indices[t]], cv[s.indices[t + 1]], cv[s.indices[t + 2]]};
                    if (ground) spotCount = spotsNear(spotList, tri[0].w, 200, spots);
                    // Recorte contra el plano cercano
                    V poly[4];
                    int np = 0;
                    for (int i = 0; i < 3; ++i) {
                        const V& A = tri[i];
                        const V& B = tri[(i + 1) % 3];
                        bool ain = A.z >= nearZ, bin = B.z >= nearZ;
                        if (ain) poly[np++] = A;
                        if (ain != bin) {
                            float k = (nearZ - A.z) / (B.z - A.z);
                            V c;
                            c.x = A.x + (B.x - A.x) * k; c.y = A.y + (B.y - A.y) * k; c.z = nearZ;
                            c.u = A.u + (B.u - A.u) * k; c.v = A.v + (B.v - A.v) * k;
                            for (int q = 0; q < 4; ++q) c.c[q] = A.c[q] + (B.c[q] - A.c[q]) * k;
                            for (int q = 0; q < 3; ++q) c.n[q] = A.n[q] + (B.n[q] - A.n[q]) * k;
                            for (int q = 0; q < 3; ++q) c.lit[q] = A.lit[q] + (B.lit[q] - A.lit[q]) * k;
                            for (int q = 0; q < 3; ++q) c.w[q] = A.w[q] + (B.w[q] - A.w[q]) * k;
                            for (int q = 0; q < 3; ++q) c.t[q] = A.t[q] + (B.t[q] - A.t[q]) * k;
                            if (np < 4) poly[np++] = c;
                        }
                    }
                    for (int f = 1; f + 1 < np; ++f) {
                        const V* P[3] = {&poly[0], &poly[f], &poly[f + 1]};
                        float sx[3], sy[3], iz[3];
                        for (int i = 0; i < 3; ++i) {
                            iz[i] = 1.0f / P[i]->z;
                            sx[i] = W * 0.5f + P[i]->x * iz[i] * focal;
                            sy[i] = H * 0.5f - P[i]->y * iz[i] * focal;
                        }
                        float area = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sx[2] - sx[0]) * (sy[1] - sy[0]);
                        if (std::fabs(area) < 1e-6f) continue;
                        // Las calcas, por delante como en android/decal_gl.h: un punto de pendiente y cuatro pasos de 24 bits
                        float leanX = 0, leanY = 0;
                        if (s.decal() && !old) {
                            leanX = std::fabs(((sy[1] - sy[2]) * iz[0] + (sy[2] - sy[0]) * iz[1] + (sy[0] - sy[1]) * iz[2]) / area);
                            leanY = std::fabs(((sx[2] - sx[1]) * iz[0] + (sx[0] - sx[2]) * iz[1] + (sx[1] - sx[0]) * iz[2]) / area);
                        }
                        const float nudge = s.decal() && !old ? std::max(leanX, leanY) + 4.0f / 16777216.0f / (gSky ? 7.0f : 3.5f) : 0;
                        // Pantalla con Y hacia abajo: antihorario en GL = área negativa aquí
                        if (glass ? (area > 0) != (side == 0) : !doubleSided && area > 0) continue;
                        int x0 = std::max(0, int(std::floor(std::min({sx[0], sx[1], sx[2]}))));
                        int x1 = std::min(W - 1, int(std::ceil(std::max({sx[0], sx[1], sx[2]}))));
                        int y0 = std::max(0, int(std::floor(std::min({sy[0], sy[1], sy[2]}))));
                        int y1 = std::min(H - 1, int(std::ceil(std::max({sy[0], sy[1], sy[2]}))));
                        float dense = 0;  // puntos de la textura por unidad del mundo
                        if (movie && T) {
                            float e[2][3], n[3];
                            for (int k = 0; k < 3; ++k) e[0][k] = P[1]->w[k] - P[0]->w[k], e[1][k] = P[2]->w[k] - P[0]->w[k];
                            n[0] = e[0][1] * e[1][2] - e[0][2] * e[1][1], n[1] = e[0][2] * e[1][0] - e[0][0] * e[1][2], n[2] = e[0][0] * e[1][1] - e[0][1] * e[1][0];
                            const float uv = (P[1]->u - P[0]->u) * (P[2]->v - P[0]->v) - (P[2]->u - P[0]->u) * (P[1]->v - P[0]->v);
                            dense = std::sqrt(std::fabs(uv) * float(T->w) * float(T->h) / (std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]) + 1e-6f));
                        }
                        for (int y = y0; y <= y1; ++y)
                            for (int x = x0; x <= x1; ++x) {
                                float px = x + 0.5f, py = y + 0.5f;
                                float w0 = ((sx[1] - px) * (sy[2] - py) - (sx[2] - px) * (sy[1] - py)) / area;
                                float w1 = ((sx[2] - px) * (sy[0] - py) - (sx[0] - px) * (sy[2] - py)) / area;
                                float w2 = 1 - w0 - w1;
                                if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                                float izp = w0 * iz[0] + w1 * iz[1] + w2 * iz[2];
                                float z = 1.0f / izp;
                                const float zd = nudge > 0 ? 1.0f / (izp + nudge) : z;  // la que se compara y se guarda
                                size_t di = size_t(y) * W + x;
                                if (zd >= depth[di]) continue;
                                float b[3] = {w0 * iz[0] * z, w1 * iz[1] * z, w2 * iz[2] * z};
                                auto lerp = [&](float V::*f) { return b[0] * (P[0]->*f) + b[1] * (P[1]->*f) + b[2] * (P[2]->*f); };
                                float c[4];
                                if (T && movie) {
                                    sampleMips(gMips[size_t(ti)], lerp(&V::u), lerp(&V::v), std::log2(std::max(1e-6f, dense * z / focal)), c);
                                } else if (T) {
                                    float u = lerp(&V::u), v = lerp(&V::v);
                                    int tx = int(std::floor(u * T->w)) % T->w; if (tx < 0) tx += T->w;
                                    int ty = int(std::floor(v * T->h)) % T->h; if (ty < 0) ty += T->h;
                                    std::memcpy(c, &T->px[(size_t(ty) * T->w + tx) * 4], 16);
                                    if (gSmooth) {  // como la gráfica, de cerca
                                        const float fu = u * float(T->w) - 0.5f, fv = v * float(T->h) - 0.5f, ax = fu - std::floor(fu), ay = fv - std::floor(fv);
                                        c[0] = c[1] = c[2] = c[3] = 0;
                                        for (int j = 0; j < 4; ++j) {
                                            const int xi = ((int(std::floor(fu)) + (j & 1)) % T->w + T->w) % T->w, yi = ((int(std::floor(fv)) + (j >> 1)) % T->h + T->h) % T->h;
                                            for (int q = 0; q < 4; ++q) c[q] += (j & 1 ? ax : 1 - ax) * (j >> 1 ? ay : 1 - ay) * T->px[(size_t(yi) * T->w + size_t(xi)) * 4 + size_t(q)];
                                        }
                                    }
                                } else {
                                    c[0] = c[1] = c[2] = c[3] = 1;
                                }
                                for (int k = 0; k < 4; ++k) {
                                    float vc = b[0] * P[0]->c[k] + b[1] * P[1]->c[k] + b[2] * P[2]->c[k];
                                    c[k] *= (k < 3 && fxSurface) ? std::pow(std::max(0.0f, vc), 2.2f) : vc;  // como los shaders: solo los efectos lo pasan a lineal
                                }
                                c[3] *= shapeAlpha;
                                if (c[3] < alphaRef || c[3] >= alphaMax) continue;
                                if (s.unlit) {
                                    if (st && st->colored) for (int k = 0; k < 3; ++k) c[k] *= std::pow(std::max(0.0f, st->color[k]), 2.2f);
                                    if (fxSurface) c[3] = fxAlpha(c[3], c, s.blendDst == 0 || s.clearPane());
                                } else {
                                    float emis[3];
                                    std::memcpy(emis, st && st->colored ? st->color : s.emissive, sizeof(emis));
                                    if (gSky && !(st && st->colored)) for (float& e : emis) e = brightEmissive(e);
                                    if (G) {  // como en los shaders: en gamma dentro (suma de luces) y en lineal fuera
                                        const float u = lerp(&V::u), v = lerp(&V::v);
                                        int gx = int(std::floor(u * G->w)) % G->w; if (gx < 0) gx += G->w;
                                        int gy = int(std::floor(v * G->h)) % G->h; if (gy < 0) gy += G->h;
                                        float far[4];
                                        if (movie) sampleMips(gMips[size_t(G - tex.data())], u, v, std::log2(std::max(1e-6f, dense * z / focal)), far);
                                        const float* g = movie ? far : &G->px[(size_t(gy) * G->w + gx) * 4];
                                        for (int k = 0; k < 3; ++k) emis[k] *= gSky ? g[k] : std::pow(g[k], 1 / 2.2f);
                                    }
                                    if (!T) for (int k = 0; k < 3; ++k) c[k] *= 0.6f;
                                    if (R) {  // relieve y brillo (world/relief.h)
                                        float wp[3], nn[3], tt[3], eye[3], l[3], shine[3], nl = 0, el = 0;
                                        for (int k = 0; k < 3; ++k) {
                                            wp[k] = b[0] * P[0]->w[k] + b[1] * P[1]->w[k] + b[2] * P[2]->w[k];
                                            nn[k] = b[0] * P[0]->n[k] + b[1] * P[1]->n[k] + b[2] * P[2]->n[k];
                                            tt[k] = b[0] * P[0]->t[k] + b[1] * P[1]->t[k] + b[2] * P[2]->t[k];
                                            eye[k] = cam.pos[k] - wp[k], nl += nn[k] * nn[k], el += eye[k] * eye[k];
                                        }
                                        nl = std::sqrt(nl) + 1e-9f, el = std::sqrt(el) + 1e-6f;
                                        for (int k = 0; k < 3; ++k) nn[k] /= nl, eye[k] /= el;
                                        // Bilineal: a un texel por punto, el relieve sale a escalones
                                        const float fu = lerp(&V::u) * R->width - 0.5f, fv = lerp(&V::v) * R->height - 0.5f;
                                        float map[4] = {0, 0, 0, 0};
                                        for (int j = 0; j < 4; ++j) {
                                            const int xi = int(std::floor(fu)) + (j & 1), yi = int(std::floor(fv)) + (j >> 1);
                                            const float ax = fu - std::floor(fu), ay = fv - std::floor(fv), k = (j & 1 ? ax : 1 - ax) * (j >> 1 ? ay : 1 - ay);
                                            const int tx = ((xi % R->width) + R->width) % R->width, ty = ((yi % R->height) + R->height) % R->height;
                                            for (int q = 0; q < 4; ++q) map[q] += k * R->rgba[(size_t(ty) * size_t(R->width) + size_t(tx)) * 4 + size_t(q)] / 255.0f;
                                        }
                                        float fine[3] = {0, 0, 0};
                                        if (gDetail && !G && !pl.actor && !s.alphaBlend && detailAmount(el) > 0) {
                                            static const Image grain = detailImage();
                                            const float gu = lerp(&V::u) * R->width / kDetailTexels * grain.width - 0.5f, gv = lerp(&V::v) * R->height / kDetailTexels * grain.height - 0.5f;
                                            for (int j = 0; j < 4; ++j) {
                                                const int xi = int(std::floor(gu)) + (j & 1), yi = int(std::floor(gv)) + (j >> 1);
                                                const float ax = gu - std::floor(gu), ay = gv - std::floor(gv), k = (j & 1 ? ax : 1 - ax) * (j >> 1 ? ay : 1 - ay) * detailAmount(el);
                                                const uint8_t* q = &grain.rgba[size_t(((yi % grain.height) + grain.height) % grain.height * grain.width + ((xi % grain.width) + grain.width) % grain.width) * 4];
                                                for (int n = 0; n < 3; ++n) fine[n] += k * (q[n] / 127.5f - 1) * (n ? kDetailSlope : kDetailColor);
                                            }
                                            for (int k = 0; k < 3; ++k) c[k] *= 1 + fine[0];
                                        }
                                        ReliefPoint rp(nn, tt, float(s.tangents[size_t(s.indices[t]) * 4 + 3]), map, reliefAmount(el), fine);
                                        const float plate = std::fabs(float(s.tangents[size_t(s.indices[t]) * 4 + 3])) / 127.0f;  // lo que le toca a esa chapa
                                        const float steel = s.steel > 0 ? s.steel * plate * reliefAmount(el) * steelBare(c) : 0;
                                        rp.shine = std::max(rp.shine, steel);
                                        for (int k = 0; k < 3; ++k) c[k] *= 1 - steel * (s.satin ? kSatinDim : kSteelDim);
                                        const float em[3] = {emis[0] * cam.emissiveMult, emis[1] * cam.emissiveMult, emis[2] * cam.emissiveMult};
                                        if (gSky) {
                                            const float seen = gSun ? sunSeen(wp, rp.n, std::hypot(wp[0] - cam.pos[0], wp[1] - cam.pos[1], wp[2] - cam.pos[2])) : 1.0f;
                                            skyVertexLight(*gSky, rp.bump, l, seen);
                                            ShineSum sun;
                                            sun.add(rp.n, gSky->sunDir, gSky->sunlightG, seen);
                                            sun.shine(rp, eye, s.gloss, shine);
                                            skySpots(spots, spotCount, wp, rp.bump, l);
                                            for (int k = 0; k < 3; ++k) l[k] += em[k];
                                        } else {
                                            reliefLight(scene, pl, wp, rp, eye, s.gloss, em, l, shine, cam.exposure, spots, spotCount);
                                        }
                                        if (around) {
                                            float mask = rp.shine, seen[3];
                                            if (mirrorMask) {
                                                const int mw = mirrorMask->width, mh = mirrorMask->height;
                                                const int tx = ((int(std::floor(lerp(&V::u) * float(mw))) % mw) + mw) % mw, ty = ((int(std::floor(lerp(&V::v) * float(mh))) % mh) + mh) % mh;
                                                mask = float(mirrorMask->rgba[size_t(ty * mw + tx) * 4]) / 255.0f * reliefAmount(el);
                                            }
                                            mirrorLight(*around, rp.bump, eye, std::max(mask * plate, steel), s.mirrorScale, l, seen, s.steel > 0, s.satin);
                                            for (int k = 0; k < 3; ++k) shine[k] += seen[k];
                                        }
                                        for (int k = 0; k < 3; ++k) c[k] = addShine(c[k] * l[k], shine[k]);
                                    } else if (gSky) {
                                        float l[3], wp[3], nn[3], len = 0;
                                        for (int k = 0; k < 3; ++k) {
                                            l[k] = b[0] * P[0]->lit[k] + b[1] * P[1]->lit[k] + b[2] * P[2]->lit[k];
                                            wp[k] = b[0] * P[0]->w[k] + b[1] * P[1]->w[k] + b[2] * P[2]->w[k];
                                            nn[k] = b[0] * P[0]->n[k] + b[1] * P[1]->n[k] + b[2] * P[2]->n[k];
                                            len += nn[k] * nn[k];
                                        }
                                        for (float& q : nn) q /= std::sqrt(len) + 1e-9f;
                                        if (gSun) {
                                            float shade[3];
                                            const float seen = sunSeen(wp, nn, std::hypot(wp[0] - cam.pos[0], wp[1] - cam.pos[1], wp[2] - cam.pos[2]));
                                            skyVertexLight(*gSky, nn, shade, 0);
                                            for (int k = 0; k < 3; ++k) l[k] = shade[k] + (l[k] - shade[k]) * seen;
                                        }
                                        skySpots(spots, spotCount, wp, nn, l);
                                        for (int k = 0; k < 3; ++k) c[k] = c[k] * l[k] + c[k] * emis[k] * cam.emissiveMult;
                                    } else {
                                        float wp[3], nn[3], l[3], len = 0;
                                        for (int k = 0; k < 3; ++k) {
                                            wp[k] = b[0] * P[0]->w[k] + b[1] * P[1]->w[k] + b[2] * P[2]->w[k];
                                            nn[k] = b[0] * P[0]->n[k] + b[1] * P[1]->n[k] + b[2] * P[2]->n[k];
                                            len += nn[k] * nn[k];
                                        }
                                        len = std::sqrt(len) + 1e-9f;
                                        for (float& q : nn) q /= len;
                                        float em[3] = {emis[0] * cam.emissiveMult, emis[1] * cam.emissiveMult,
                                                             emis[2] * cam.emissiveMult};
                                        for (int i = 0; i < spotCount; ++i) addSpot(*spots[i], wp, nn, 1, em);
                                        pixelLight(scene, pl, wp, nn, em, l, cam.exposure);
                                        for (int k = 0; k < 3; ++k) c[k] *= l[k];
                                    }
                                }
                                {
                                    float rx = (px - W * 0.5f) / focal, ry = (py - H * 0.5f) / focal;
                                    float dist = z * std::sqrt(1 + rx * rx + ry * ry);
                                    float fog = gSky ? skyFog(*gSky, dist) : fogFactor(scene, dist);
                                    const float* fc = gSky ? gSky->fogColor : scene.fogColor;
                                    bool additive = s.alphaBlend && s.blendDst == 0;
                                    if (s.blendDst == 2 && s.alphaBlend) {  // multiplica lo de detrás: la niebla lo apaga
                                        for (int k = 0; k < 3; ++k) c[k] += (1 - c[k]) * fog;
                                    } else for (int k = 0; k < 3; ++k)
                                        c[k] = additive ? c[k] * (1 - fog) : c[k] + (fc[k] - c[k]) * fog;
                                }
                                float* dst = &color[di * 4];
                                if (pass == kOpaque || pass == kCutPass || pass == kHairCorePass) depth[di] = zd, perPoint[di] = uint8_t(std::count_if(spots, spots + spotCount, [&](const SpotLight* q) {
                                    float r2 = 0;
                                    for (int k = 0; k < 3; ++k) { const float at = b[0] * P[0]->w[k] + b[1] * P[1]->w[k] + b[2] * P[2]->w[k] - q->pos[k]; r2 += at * at; }
                                    return r2 < q->radius * q->radius;
                                }));
                                if (pass == kOpaque) {
                                    std::memcpy(dst, c, 12);
                                    if (tracePoint(x, y)) std::printf("  opaco a %.0f: %s forma %d color %.3f %.3f %.3f\n", z, traceName(scene, pl), traceShape(scene, pl, s), c[0], c[1], c[2]);
                                } else {
                                    float sf[3], df[3];
                                    for (int k = 0; k < 3; ++k) {
                                        sf[k] = blendF(s.blendSrc, c, dst, k);
                                        df[k] = blendF(s.blendDst, c, dst, k);
                                    }
                                    for (int k = 0; k < 3; ++k) dst[k] = c[k] * sf[k] + dst[k] * df[k];
                                    if (tracePoint(x, y))
                                        std::printf("  capa a %.0f: %s forma %d %s mezcla %d/%d color %.3f %.3f %.3f alfa %.3f -> %.3f %.3f %.3f\n", z, traceName(scene, pl), traceShape(scene, pl, s),
                                                    area > 0 ? "DETRAS" : "delante", s.blendSrc, s.blendDst, c[0], c[1], c[2], c[3], dst[0], dst[1], dst[2]);
                                }
                            }
                    }
                }
            }
        };
        auto drawFrame = [&](const FxFrame& F) {
            Placement none{};
            float id[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, F.origin[0], F.origin[1], F.origin[2], 1};
            for (const FxBatch& b : F.batches)
                for (uint32_t q = b.firstQuad; q < b.firstQuad + b.quads; ++q) {
                    NifShape s;
                    s.unlit = s.alphaBlend = true;
                    s.blendSrc = b.src, s.blendDst = b.dst;
                    for (int k = 0; k < 4; ++k) {
                        const FxVertex& v = F.vertices[q * 4 + size_t(k)];
                        s.positions.insert(s.positions.end(), v.pos, v.pos + 3);
                        s.uvs.insert(s.uvs.end(), v.uv, v.uv + 2);
                        s.colors.insert(s.colors.end(), v.color, v.color + 4);
                    }
                    s.indices = {0, 1, 2, 0, 2, 3};
                    drawShape(none, s, id, int(b.texture) - 1, nullptr);
                }
        };
        auto drawScene = [&](const CellScene& sc, const SceneFx* fx, int base) {
        struct Turn { float first; size_t place; int shape; };  // shape: solo esa (NifShape::alone), o -1
        std::vector<Turn> order;
        for (size_t pi = 0; pi < sc.placements.size(); ++pi) {
            const Placement& pl = sc.placements[pi];
            if (pl.hidden) continue;  // puerta abierta o personaje desactivado
            if (movie && pl.radius > 0) {  // lo que no sale en la imagen
                float c[3] = {0, 0, 0};
                for (int k = 0; k < 3; ++k) c[0] += (pl.center[k] - cam.pos[k]) * right[k], c[1] += (pl.center[k] - cam.pos[k]) * up[k], c[2] += (pl.center[k] - cam.pos[k]) * fwd[k];
                const float ex = W * 0.5f / focal, ey = H * 0.5f / focal;
                if (c[2] < -pl.radius || (std::fabs(c[0]) - c[2] * ex) / std::sqrt(1 + ex * ex) > pl.radius || (std::fabs(c[1]) - c[2] * ey) / std::sqrt(1 + ey * ey) > pl.radius) continue;
            }
            float d2 = 0;
            for (int k = 0; k < 3; ++k) d2 += (pl.center[k] - cam.pos[k]) * (pl.center[k] - cam.pos[k]);
            // Lo transparente, de lejos a cerca, y las sombras pintadas antes que nada (android/main.cpp)
            const auto& shapes = sc.models[size_t(pl.model)].shapes;
            const bool painted = pass == kBlend && !gSky && std::all_of(shapes.begin(), shapes.end(), [](const NifShape& s) { return !s.alphaBlend || s.hair || s.cutSolid() || s.paintedShadow() || s.alone; });
            order.push_back({painted ? -1e30f : pass == kBlend || pass == kCutPass ? -d2 : 0.0f, pi, -1});
            if (pass != kBlend || gSky) continue;
            for (size_t si = 0; si < shapes.size(); ++si) {
                if (shapes[si].alone) order.push_back({-glassFar2(shapes[si].center, pl.m, cam.pos), pi, int(si)});
            }
        }
        std::stable_sort(order.begin(), order.end(), [](auto& a, auto& b) { return a.first < b.first; });
        for (auto& [far, pi, only] : order) {
            const Placement& pl = sc.placements[pi];
            const NifModel& model = sc.models[size_t(pl.model)];
            const auto* states = fx ? fx->shapes(int(pi)) : nullptr;
            for (size_t si = 0; si < model.shapes.size(); ++si) {
                const NifShape& s = model.shapes[si];
                const bool hair = s.hair && !gOldHair;
                const bool blends = s.alphaBlend && (!gSky || !s.alphaTest || s.unlit);  // fuera, con recorte van como opacas (exterior_gl.cpp)
                if (hair ? pass != kHairCorePass && pass != kHairEdgePass : pass != (!blends ? kOpaque : !gSky && s.cutSolid() ? kCutPass : kBlend)) continue;
                if (pass == kBlend && !gSky && (only >= 0 ? int(si) != only : s.alone)) continue;
                if (gWater && isWaterShape(s)) continue;
                if (s.unlit && s.alphaBlend && !gFx) continue;
                const FxShapeState* st = states ? &(*states)[si] : nullptr;
                if (st && st->hidden) continue;
                float pm[16];
                std::memcpy(pm, pl.m, sizeof(pm));
                if (st && st->moved)
                    for (int c = 0; c < 4; ++c)
                        for (int r = 0; r < 3; ++r) {
                            float v = c == 3 ? pl.m[12 + r] : 0;
                            for (int k = 0; k < 3; ++k) v += pl.m[k * 4 + r] * (c == 3 ? st->delta.t[k] : st->delta.s * st->delta.r[k * 3 + c]);
                            pm[c * 4 + r] = v;
                        }
                const int ti = sc.shapeTexture[size_t(pl.model)][si];
                drawShape(pl, s, pm, ti < 0 ? -1 : base + ti, st);
            }
        }
        };
        drawScene(scene, gFx ? gFx->scene : nullptr, 0);
        if (pass == kBlend && gFx && gFx->marks) drawFrame(*gFx->marks);
        if (gFx && gFx->burst) drawScene(*gFx->burst, gFx->burstFx, gFx->shared ? 0 : int(own));
        if (pass == kBlend && gFx && gFx->frame) drawFrame(*gFx->frame);
    }

    if (gSky)
        for (size_t i = 0; i < size_t(W) * H; ++i) skyGrade(*gSky, &color[i * 4]);
    if (gQuads)
        for (const PreviewQuad& q : *gQuads) {
            const float n[3] = {q.right[1] * q.up[2] - q.right[2] * q.up[1], q.right[2] * q.up[0] - q.right[0] * q.up[2],
                                q.right[0] * q.up[1] - q.right[1] * q.up[0]};
            auto dot3 = [](const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
            const float c[3] = {q.center[0] - cam.pos[0], q.center[1] - cam.pos[1], q.center[2] - cam.pos[2]};
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x) {
                    const float rx = (x + 0.5f - W * 0.5f) / focal, ry = (H * 0.5f - y - 0.5f) / focal;
                    float d[3], p[3];
                    for (int k = 0; k < 3; ++k) d[k] = fwd[k] + right[k] * rx + up[k] * ry;
                    const float t = dot3(c, n) / dot3(d, n);
                    if (!(t > 0)) continue;
                    for (int k = 0; k < 3; ++k) p[k] = d[k] * t - c[k];
                    const float u = dot3(p, q.right) / dot3(q.right, q.right), v = dot3(p, q.up) / dot3(q.up, q.up);
                    if (std::fabs(u) >= 1 || std::fabs(v) >= 1) continue;
                    const uint8_t* s = &(*q.rgba)[(size_t((1 - v) * 0.5f * q.h) * size_t(q.w) + size_t((u + 1) * 0.5f * q.w)) * 4];
                    float* o = &color[(size_t(y) * W + x) * 4];
                    for (int k = 0; k < 3; ++k) o[k] += (toLinear(s[k]) - o[k]) * (s[3] / 255.0f);
                }
        }
    if (gInto) {
        gInto->resize(size_t(W / 2) * size_t(H / 2) * 3);
        for (int y = 0; y < H / 2; ++y)
            for (int x = 0; x < W / 2; ++x)
                for (int k = 0; k < 3; ++k) {
                    float s = 0;
                    for (int j = 0; j < 4; ++j) s += std::clamp(color[(size_t(y * 2 + (j >> 1)) * size_t(W) + size_t(x * 2 + (j & 1))) * 4 + size_t(k)], 0.0f, 1.0f);
                    (*gInto)[(size_t(y) * size_t(W / 2) + size_t(x)) * 3 + size_t(k)] = toSrgb(s / 4);
                }
        return true;
    }
    std::vector<uint8_t> rgb(size_t(W) * H * 3);
    for (size_t i = 0; i < size_t(W) * H; ++i)
        for (int k = 0; k < 3; ++k) rgb[i * 3 + k] = toSrgb(color[i * 4 + k]);
    return writePng(pngPath, W, H, rgb);
}

}  // namespace f3
