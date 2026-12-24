#include "world/menu_slides.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "data/dds.h"
#include "world/cell.h"

namespace f3 {
namespace {

std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c + 32);
    return s;
}

// Textura de cada TileShaderProperty (el sombreador de los menús): nombre al final del bloque, con su largo delante
std::string tileTexture(const uint8_t* b, size_t size) {
    constexpr size_t kAt = 0x22;
    uint32_t n = 0;
    if (size < kAt + 4) return {};
    std::memcpy(&n, b + kAt, 4);
    if (n > size - kAt - 4) return {};
    std::string s = lower(std::string(reinterpret_cast<const char*>(b + kAt + 4), n));
    return s.rfind("textures\\", 0) == 0 ? s.substr(9) : s;
}

// Marcas «sound: X» de una secuencia: van en el primer NiTextKeyExtraData que viene detrás de ella
void readSounds(const std::vector<uint8_t>& b, const NifBlocks& h, const char* sequence, std::vector<std::pair<float, std::string>>& out) {
    out.clear();
    bool mine = false;
    for (size_t i = 0; i < h.blockType.size(); ++i) {
        const std::string& type = h.typeNames[h.blockType[i]];
        const uint8_t* p = b.data() + h.blockStart[i];
        const size_t size = h.blockSize[i];
        int32_t name = -1;
        if (type == "NiControllerSequence" && size >= 4) {
            std::memcpy(&name, p, 4);
            mine = name >= 0 && size_t(name) < h.strings.size() && lower(h.strings[size_t(name)]) == sequence;
        } else if (mine && type == "NiTextKeyExtraData" && size >= 8) {
            uint32_t n = 0;  // nombre, número de marcas y, de cada una, el segundo y el texto
            std::memcpy(&n, p + 4, 4);
            for (size_t k = 0; k < n && 8 + (k + 1) * 8 <= size; ++k) {
                float at = 0;
                std::memcpy(&at, p + 8 + k * 8, 4), std::memcpy(&name, p + 12 + k * 8, 4);
                if (name < 0 || size_t(name) >= h.strings.size()) continue;
                const std::string& s = h.strings[size_t(name)];
                const size_t a = s.find_first_not_of(" \t", 6), e = s.find_last_not_of(" \t\r\n");
                if (lower(s).rfind("sound:", 0) == 0 && a != std::string::npos) out.push_back({at, s.substr(a, e - a + 1)});
            }
            return;
        }
    }
}

// La textura de una forma es la del primer TileShaderProperty que viene detrás de ella
std::string shapeTexture(const std::vector<uint8_t>& b, const NifBlocks& h, const NifShape& s) {
    for (size_t i = size_t(std::max(0, s.block)); i < h.blockType.size(); ++i)
        if (h.typeNames[h.blockType[i]] == "TileShaderProperty") return tileTexture(b.data() + h.blockStart[i], h.blockSize[i]);
    return {};
}

int textureIndex(std::vector<std::string>& all, const std::string& tex) {
    auto it = std::find(all.begin(), all.end(), tex);
    const int id = int(it - all.begin());
    if (it == all.end()) all.push_back(tex);
    return id;
}

// Factores de NiAlphaProperty: 1,2 = 0 y color (multiplica); destino 0 = 1 (suma)
MenuSlides::Blend blendOf(const NifShape& s) {
    return s.blendSrc == 1 && s.blendDst == 2 ? MenuSlides::kMultiply : s.blendDst == 0 ? MenuSlides::kAdd : MenuSlides::kOver;
}

struct P { float v[4]; };
// Recorta un polígono por el borde donde sign * (eje - limit) <= 0
void clip(std::vector<P>& poly, int axis, float limit, float sign) {
    std::vector<P> out;
    for (size_t i = 0; i < poly.size(); ++i) {
        const P &a = poly[i], &b = poly[(i + 1) % poly.size()];
        const float da = sign * (a.v[axis] - limit), db = sign * (b.v[axis] - limit);
        if (da <= 0) out.push_back(a);
        if ((da < 0 && db > 0) || (da > 0 && db < 0)) {
            P p;
            for (int k = 0; k < 4; ++k) p.v[k] = a.v[k] + (b.v[k] - a.v[k]) * (da / (da - db));
            out.push_back(p);
        }
    }
    poly = std::move(out);
}

// Regla de relleno de las GPU: un píxel justo en el borde de dos triángulos solo lo pinta uno (los bordes de arriba y de
// la izquierda); si no, en la diagonal de cada cuadro se multiplicaría dos veces
bool inside(float e, const float* a, const float* b, float area) {
    if (e != 0) return e > 0;
    const float dx = (b[0] - a[0]) * (area > 0 ? 1.0f : -1.0f), dy = (b[1] - a[1]) * (area > 0 ? 1.0f : -1.0f);
    return dy < 0 || (dy == 0 && dx > 0);
}

}  // namespace

bool MenuSlides::load(const GameData& data, std::string* error) {
    auto fail = [&](const char* why) {
        if (error) *error = why;
        model_ = {};
        return false;
    };
    std::vector<uint8_t> b;
    NifBlocks h;
    NifSequences seq;
    if (!data.read("meshes\\interface\\loading\\loadinganim01.nif", b)) return fail("no está loadinganim01.nif");
    if (!loadNif(b.data(), b.size(), model_, error) || !readNifBlocks(b.data(), b.size(), h, error) || !loadNifSequences(b.data(), b.size(), seq, error))
        return fail("loadinganim01.nif no se entiende");
    static const char* const kNames[kMoves] = {"left", "forward", "backward"};
    for (int m = 0; m < kMoves; ++m) {
        const NifSequence* s = seq.find(kNames[m]);
        if (!s || s->anim.duration <= 0) return fail("loadinganim01.nif sin secuencias");
        anim_[m] = s->anim;
        readSounds(b, h, kNames[m], sounds_[m]);
    }
    bool plate = false;
    for (const NifShape& s : model_.shapes) {
        const std::string name = lower(s.name);
        int id = name.rfind("slide01", 0) == 0 ? kCurrent : name.rfind("slide02", 0) == 0 ? kIncoming : 0;
        if (!id) id = textureIndex(textures_, shapeTexture(b, h, s));
        shapeTex_.push_back(id);
        shapeBlend_.push_back(blendOf(s));
        if (name.rfind("background", 0) == 0) {
            // La placa llena la pantalla de alto; de ancho es de 16:9 y en la de 4:3 le sobran los lados
            float lo = 1e9f, hi = -1e9f;
            for (size_t k = 0; k + 2 < s.positions.size(); k += 3) lo = std::min(lo, s.positions[k + 1]), hi = std::max(hi, s.positions[k + 1]);
            plateZ_ = s.positions.size() > 2 ? s.positions[2] : 0, plateH_ = hi - lo;
            plate = plateZ_ > 0 && plateH_ > 0;
        }
    }
    return plate ? true : fail("loadinganim01.nif sin placa");
}

void MenuSlides::at(Move m, float t, float w, float h, std::vector<Layer>& out) const {
    out.clear();
    if (!ready()) return;
    std::map<std::string, KfKey> pose;
    std::vector<NifXform> delta;
    anim_[m].sample(std::clamp(t, 0.0f, anim_[m].duration), pose);
    poseRigidShapes(model_, pose, delta);
    std::vector<std::pair<float, size_t>> order;  // el fondo es lo más lejano
    for (size_t i = 0; i < model_.shapes.size(); ++i) {
        float p[3];
        if (model_.shapes[i].positions.empty()) continue;
        delta[i].apply(model_.shapes[i].positions.data(), p);
        order.push_back({-p[2], i});
    }
    std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<P> poly;
    for (const auto& o : order) {
        const NifShape& s = model_.shapes[o.second];
        if (s.uvs.size() / 2 < s.positions.size() / 3) continue;
        Layer l;
        l.texture = shapeTex_[o.second], l.blend = shapeBlend_[o.second];
        for (size_t k = 0; k + 2 < s.indices.size(); k += 3) {
            poly.clear();
            for (size_t c = 0; c < 3; ++c) {
                const size_t v = s.indices[k + c];
                float p[3];
                delta[o.second].apply(&s.positions[v * 3], p);
                // La Y del NIF va hacia abajo, como la V de la textura
                const float zoom = h / plateH_ * plateZ_ / std::max(1.0f, p[2]);
                poly.push_back({{w / 2 + p[0] * zoom, h / 2 + p[1] * zoom, s.uvs[v * 2], s.uvs[v * 2 + 1]}});
            }
            clip(poly, 0, 0, -1), clip(poly, 0, w, 1), clip(poly, 1, 0, -1), clip(poly, 1, h, 1);
            for (size_t c = 2; c < poly.size(); ++c)
                for (const P* q : {&poly[0], &poly[c - 1], &poly[c]}) l.verts.insert(l.verts.end(), q->v, q->v + 4);
        }
        if (!l.verts.empty()) out.push_back(std::move(l));
    }
}

bool MenuWheel::load(const GameData& data, std::string* error) {
    std::vector<uint8_t> b;
    NifBlocks h;
    NifSequences seq;
    const NifSequence* idle = nullptr;
    if (data.read("meshes\\interface\\circular loading\\loading01.nif", b) && loadNif(b.data(), b.size(), model_, error) &&
        readNifBlocks(b.data(), b.size(), h, error) && loadNifSequences(b.data(), b.size(), seq, error))
        idle = seq.find("Idle");
    if (!idle || idle->anim.duration <= 0) {
        if (error && error->empty()) *error = "loading01.nif no está o no trae su secuencia";
        model_ = {};
        return false;
    }
    idle_ = idle->anim;
    for (const NifShape& s : model_.shapes) {
        shapeTex_.push_back(textureIndex(textures_, shapeTexture(b, h, s)));
        shapeBlend_.push_back(blendOf(s));
    }
    return true;
}

void MenuWheel::at(float t, float x, float y, float scale, std::vector<MenuSlides::Layer>& out) const {
    out.clear();
    if (!ready()) return;
    std::map<std::string, KfKey> pose;
    std::vector<NifXform> delta;
    idle_.sample(std::fmod(std::max(0.0f, t), idle_.duration), pose);
    poseRigidShapes(model_, pose, delta);
    for (size_t i = 0; i < model_.shapes.size(); ++i) {
        const NifShape& s = model_.shapes[i];
        if (s.uvs.size() / 2 < s.positions.size() / 3) continue;
        MenuSlides::Layer l;
        l.texture = shapeTex_[i], l.blend = shapeBlend_[i];
        for (const auto v : s.indices) {
            float p[3];
            delta[i].apply(&s.positions[size_t(v) * 3], p);
            // La secuencia la tumba en el plano XY, con la Y hacia abajo, como las ilustraciones
            const float q[4] = {x + p[0] * scale, y + p[1] * scale, s.uvs[size_t(v) * 2], s.uvs[size_t(v) * 2 + 1]};
            l.verts.insert(l.verts.end(), q, q + 4);
        }
        out.push_back(std::move(l));
    }
}

void paintSlides(const std::vector<MenuSlides::Layer>& layers, const std::vector<Image>& images, const Image* current,
                 const Image* incoming, int w, int h, std::vector<uint8_t>& out, bool clear) {
    if (clear) {
        out.assign(size_t(w) * size_t(h) * 4, 0);
        for (size_t i = 3; i < out.size(); i += 4) out[i] = 255;
    }
    for (const auto& l : layers) {
        const Image* im = l.texture == MenuSlides::kCurrent ? current : l.texture == MenuSlides::kIncoming ? incoming : &images[size_t(l.texture)];
        if (!im || im->rgba.empty()) continue;
        for (size_t k = 0; k + 11 < l.verts.size(); k += 12) {
            const float *a = &l.verts[k], *b = a + 4, *c = a + 8;
            const float area = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
            if (std::fabs(area) < 1e-6f) continue;
            const int x0 = std::max(0, int(std::min({a[0], b[0], c[0]}))), x1 = std::min(w - 1, int(std::max({a[0], b[0], c[0]})));
            const int y0 = std::max(0, int(std::min({a[1], b[1], c[1]}))), y1 = std::min(h - 1, int(std::max({a[1], b[1], c[1]})));
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    const float px = float(x) + 0.5f, py = float(y) + 0.5f;
                    const float eb = ((px - a[0]) * (c[1] - a[1]) - (py - a[1]) * (c[0] - a[0])) / area;
                    const float ec = ((b[0] - a[0]) * (py - a[1]) - (b[1] - a[1]) * (px - a[0])) / area;
                    const float ea = ((b[0] - px) * (c[1] - py) - (b[1] - py) * (c[0] - px)) / area;
                    if (!inside(ea, b, c, area) || !inside(eb, c, a, area) || !inside(ec, a, b, area)) continue;
                    const float u = (a[2] * ea + b[2] * eb + c[2] * ec) * float(im->width) - 0.5f, v = (a[3] * ea + b[3] * eb + c[3] * ec) * float(im->height) - 0.5f;
                    const float cu = std::clamp(u, 0.0f, float(im->width - 1)), cv = std::clamp(v, 0.0f, float(im->height - 1));
                    const int u0 = int(cu), v0 = int(cv), u1 = std::min(u0 + 1, im->width - 1), v1 = std::min(v0 + 1, im->height - 1);
                    const float fu = cu - float(u0), fv = cv - float(v0);
                    uint8_t* d = &out[(size_t(y) * size_t(w) + size_t(x)) * 4];
                    float s[4];
                    for (int n = 0; n < 4; ++n) {
                        auto at = [&](int uu, int vv) { return float(im->rgba[(size_t(vv) * size_t(im->width) + size_t(uu)) * 4 + size_t(n)]); };
                        s[n] = (at(u0, v0) * (1 - fu) + at(u1, v0) * fu) * (1 - fv) + (at(u0, v1) * (1 - fu) + at(u1, v1) * fu) * fv;
                    }
                    for (int n = 0; n < 3; ++n) {
                        const float al = s[3] / 255, o = float(d[n]);
                        const float r = l.blend == MenuSlides::kMultiply ? o * s[n] / 255 : l.blend == MenuSlides::kAdd ? o + s[n] * al : s[n] * al + o * (1 - al);
                        d[n] = uint8_t(std::lround(std::clamp(r, 0.0f, 255.0f)));
                    }
                }
        }
    }
}

}  // namespace f3
