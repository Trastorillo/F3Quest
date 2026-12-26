#include "preview.h"

#include "world/fx.h"
#include "world/lighting.h"
#include "world/relief.h"
#include "world/spot.h"
#include "world/weather.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace f3 {
namespace {

// ------------------------------------------------------------------ PNG sin comprimir (bloques "stored")
uint32_t crcTable[256];
void initCrc() {
    for (uint32_t n = 0; n < 256; ++n) {
        uint32_t c = n;
        for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        crcTable[n] = c;
    }
}
uint32_t crc(const uint8_t* p, size_t n, uint32_t c = 0xFFFFFFFFu) {
    for (size_t i = 0; i < n; ++i) c = crcTable[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return c;
}
void put32(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back(uint8_t(x >> 24)); v.push_back(uint8_t(x >> 16)); v.push_back(uint8_t(x >> 8)); v.push_back(uint8_t(x));
}
void chunk(std::vector<uint8_t>& out, const char* type, const std::vector<uint8_t>& data) {
    put32(out, uint32_t(data.size()));
    std::vector<uint8_t> td(type, type + 4);
    td.insert(td.end(), data.begin(), data.end());
    out.insert(out.end(), td.begin(), td.end());
    put32(out, crc(td.data(), td.size()) ^ 0xFFFFFFFFu);
}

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
const PreviewFx* gFx = nullptr;
bool gGlow = true;
bool gOldHair = false;
enum Pass { kOpaque, kHairCorePass, kHairEdgePass, kBlend, kPasses };  // el orden de drawScene (android/main.cpp)

}  // namespace

void setPreviewSky(const SkyState* sky) { gSky = sky; }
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

bool writePng(const std::string& path, int w, int h, const std::vector<uint8_t>& rgb) {
    initCrc();
    std::vector<uint8_t> raw;
    raw.reserve(size_t(h) * (w * 3 + 1));
    for (int y = 0; y < h; ++y) {
        raw.push_back(0);
        raw.insert(raw.end(), rgb.begin() + size_t(y) * w * 3, rgb.begin() + size_t(y + 1) * w * 3);
    }
    std::vector<uint8_t> z = {0x78, 0x01};
    uint32_t a = 1, b = 0;
    for (uint8_t c : raw) { a = (a + c) % 65521; b = (b + a) % 65521; }
    for (size_t p = 0; p < raw.size() || p == 0;) {
        size_t n = std::min<size_t>(65535, raw.size() - p);
        bool last = p + n >= raw.size();
        z.push_back(last ? 1 : 0);
        z.push_back(uint8_t(n)); z.push_back(uint8_t(n >> 8));
        z.push_back(uint8_t(~n)); z.push_back(uint8_t(~n >> 8));
        z.insert(z.end(), raw.begin() + p, raw.begin() + p + n);
        p += n;
        if (last) break;
    }
    put32(z, (b << 16) | a);
    std::vector<uint8_t> out = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    std::vector<uint8_t> ihdr;
    put32(ihdr, uint32_t(w)); put32(ihdr, uint32_t(h));
    ihdr.insert(ihdr.end(), {8, 2, 0, 0, 0});
    chunk(out, "IHDR", ihdr);
    chunk(out, "IDAT", z);
    chunk(out, "IEND", {});
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    std::fwrite(out.data(), 1, out.size(), f);
    std::fclose(f);
    return true;
}

static const std::vector<PreviewQuad>* gQuads = nullptr;
void setPreviewQuads(const std::vector<PreviewQuad>* quads) { gQuads = quads; }

bool renderPreview(const CellScene& scene, const std::vector<Image>& images, const PreviewCamera& cam, int W, int H,
                   const std::string& pngPath) {
    // Texturas a lineal
    const size_t own = images.size(), more = gFx && gFx->burstImages ? gFx->burstImages->size() : 0;
    std::vector<LinearImage> tex(own + more);
    for (size_t i = 0; i < tex.size(); ++i) {
        const Image& im = i < own ? images[i] : (*gFx->burstImages)[i - own];
        tex[i].w = im.width;
        tex[i].h = im.height;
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
    std::vector<uint8_t> perPoint(depth.size(), 0);  // cuántos focos se calculan en cada punto

    // Agua: entre lo opaco y lo transparente, como en las gafas. Cada píxel corta su rayo con el triángulo.
    auto drawWater = [&] {
        float sky[kWaterSky][3];
        waterSky(*gSky, sky);
        for (size_t si = 0; si < gWater->surfaces.size(); ++si) {
            const WaterSurface& s = gWater->surfaces[si];
            const WaterWaves& ww = gWater->waves[si];
            float scroll[2][2];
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
                float lx = 1e30f, hx = -1e30f, ly = 1e30f, hy = -1e30f;
                int behind = 0;
                for (int i = 0; i < 3; ++i) {
                    P[i] = &s.vertices[size_t(s.indices[t + i]) * 4];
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
                        float slope[2] = {0, 0}, toEye[3], c[3], through;
                        for (int i = 0; i < 2; ++i) {
                            float g[2];
                            wave(i, (cam.pos[0] + d[0] * z) / s.look->uvScale + scroll[i][0],
                                 (cam.pos[1] + d[1] * z) / s.look->uvScale + scroll[i][1], g);
                            slope[0] += g[0];
                            slope[1] += g[1];
                        }
                        for (int k = 0; k < 3; ++k) toEye[k] = -d[k] * z;
                        shadeWater(*s.look, *gSky, sky, slope, dw, toEye, c, through);
                        float* dst = &color[(size_t(y) * W + x) * 4];
                        for (int k = 0; k < 3; ++k) dst[k] = c[k] + dst[k] * through;
                    }
            }
        }
    };
    const std::vector<const SpotLight*> spotList = spotsOn(scene);
    struct Report {
        const std::vector<uint8_t>& n;
        size_t lamps;
        ~Report() {
            if (!lamps) return;
            size_t any = 0, sum = 0, many = 0;
            for (uint8_t c : n) any += c > 0, sum += c, many += c > 4;
            std::printf("focos encendidos: %zu; el %.0f %% de los puntos calcula alguno (%.2f de media por punto; con más de 4, el %.0f %%)\n", lamps, 100.0 * double(any) / double(n.size()), double(sum) / double(n.size()), 100.0 * double(many) / double(n.size()));
        }
    } report{perPoint, spotList.size()};
    for (int pass = 0; pass < kPasses; ++pass) {
        if (pass == kBlend && gSky && gWater) drawWater();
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
                bool doubleSided = s.doubleSided || (s.alphaBlend && (!s.hair || gOldHair));  // el pelo trae sus dos caras hechas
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

                for (size_t t = 0; t + 2 < s.indices.size(); t += 3) {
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
                        // Pantalla con Y hacia abajo: antihorario en GL = área negativa aquí
                        if (!doubleSided && area > 0) continue;
                        int x0 = std::max(0, int(std::floor(std::min({sx[0], sx[1], sx[2]}))));
                        int x1 = std::min(W - 1, int(std::ceil(std::max({sx[0], sx[1], sx[2]}))));
                        int y0 = std::max(0, int(std::floor(std::min({sy[0], sy[1], sy[2]}))));
                        int y1 = std::min(H - 1, int(std::ceil(std::max({sy[0], sy[1], sy[2]}))));
                        for (int y = y0; y <= y1; ++y)
                            for (int x = x0; x <= x1; ++x) {
                                float px = x + 0.5f, py = y + 0.5f;
                                float w0 = ((sx[1] - px) * (sy[2] - py) - (sx[2] - px) * (sy[1] - py)) / area;
                                float w1 = ((sx[2] - px) * (sy[0] - py) - (sx[0] - px) * (sy[2] - py)) / area;
                                float w2 = 1 - w0 - w1;
                                if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                                float izp = w0 * iz[0] + w1 * iz[1] + w2 * iz[2];
                                float z = 1.0f / izp;
                                size_t di = size_t(y) * W + x;
                                if (z >= depth[di]) continue;
                                float b[3] = {w0 * iz[0] * z, w1 * iz[1] * z, w2 * iz[2] * z};
                                auto lerp = [&](float V::*f) { return b[0] * (P[0]->*f) + b[1] * (P[1]->*f) + b[2] * (P[2]->*f); };
                                float c[4];
                                if (T) {
                                    float u = lerp(&V::u), v = lerp(&V::v);
                                    int tx = int(std::floor(u * T->w)) % T->w; if (tx < 0) tx += T->w;
                                    int ty = int(std::floor(v * T->h)) % T->h; if (ty < 0) ty += T->h;
                                    std::memcpy(c, &T->px[(size_t(ty) * T->w + tx) * 4], 16);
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
                                    if (fxSurface) c[3] = fxAlpha(c[3], c, s.blendDst == 0);
                                } else {
                                    float emis[3];
                                    std::memcpy(emis, st && st->colored ? st->color : s.emissive, sizeof(emis));
                                    if (gSky && !(st && st->colored)) for (float& e : emis) e = brightEmissive(e);
                                    if (G) {  // como en los shaders: en gamma dentro (suma de luces) y en lineal fuera
                                        const float u = lerp(&V::u), v = lerp(&V::v);
                                        int gx = int(std::floor(u * G->w)) % G->w; if (gx < 0) gx += G->w;
                                        int gy = int(std::floor(v * G->h)) % G->h; if (gy < 0) gy += G->h;
                                        const float* g = &G->px[(size_t(gy) * G->w + gx) * 4];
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
                                        const ReliefPoint rp(nn, tt, float(s.tangents[size_t(s.indices[t]) * 4 + 3]), map, reliefAmount(el));
                                        const float em[3] = {emis[0] * cam.emissiveMult, emis[1] * cam.emissiveMult, emis[2] * cam.emissiveMult};
                                        if (gSky) {
                                            skyVertexLight(*gSky, rp.bump, l);
                                            ShineSum sun;
                                            sun.add(rp.n, gSky->sunDir, gSky->sunlightG, 1);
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
                                            mirrorLight(*around, rp.bump, eye, mask, s.mirrorScale, l, seen);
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
                                if (pass == kOpaque || pass == kHairCorePass) depth[di] = z, perPoint[di] = uint8_t(std::count_if(spots, spots + spotCount, [&](const SpotLight* q) {
                                    float r2 = 0;
                                    for (int k = 0; k < 3; ++k) { const float at = b[0] * P[0]->w[k] + b[1] * P[1]->w[k] + b[2] * P[2]->w[k] - q->pos[k]; r2 += at * at; }
                                    return r2 < q->radius * q->radius;
                                }));
                                if (pass == kOpaque) {
                                    std::memcpy(dst, c, 12);
                                } else {
                                    float sf[3], df[3];
                                    for (int k = 0; k < 3; ++k) {
                                        sf[k] = blendF(s.blendSrc, c, dst, k);
                                        df[k] = blendF(s.blendDst, c, dst, k);
                                    }
                                    for (int k = 0; k < 3; ++k) dst[k] = c[k] * sf[k] + dst[k] * df[k];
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
        std::vector<std::pair<float, size_t>> order;
        for (size_t pi = 0; pi < sc.placements.size(); ++pi) {
            const Placement& pl = sc.placements[pi];
            if (pl.hidden) continue;  // puerta abierta o personaje desactivado
            float d2 = 0;
            for (int k = 0; k < 3; ++k) d2 += (pl.center[k] - cam.pos[k]) * (pl.center[k] - cam.pos[k]);
            order.push_back({pass == kBlend && gSky ? -d2 : 0.0f, pi});  // fuera, los transparentes de lejos a cerca; dentro no se ordenan
        }
        std::stable_sort(order.begin(), order.end(), [](auto& a, auto& b) { return a.first < b.first; });
        for (auto& [far, pi] : order) {
            const Placement& pl = sc.placements[pi];
            const NifModel& model = sc.models[size_t(pl.model)];
            const auto* states = fx ? fx->shapes(int(pi)) : nullptr;
            for (size_t si = 0; si < model.shapes.size(); ++si) {
                const NifShape& s = model.shapes[si];
                const bool hair = s.hair && !gOldHair;
                const bool blends = s.alphaBlend && (!gSky || !s.alphaTest || s.unlit);  // fuera, con recorte van como opacas (exterior_gl.cpp)
                if (hair ? pass != kHairCorePass && pass != kHairEdgePass : pass != (blends ? kBlend : kOpaque)) continue;
                if (gSky && gWater && isWaterShape(s)) continue;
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
        if (gFx && gFx->burst) drawScene(*gFx->burst, gFx->burstFx, int(own));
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
    std::vector<uint8_t> rgb(size_t(W) * H * 3);
    for (size_t i = 0; i < size_t(W) * H; ++i)
        for (int k = 0; k < 3; ++k) rgb[i * 3 + k] = toSrgb(color[i * 4 + k]);
    return writePng(pngPath, W, H, rgb);
}

}  // namespace f3
