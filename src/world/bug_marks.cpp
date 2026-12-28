#include "world/bug_marks.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <system_error>

#include "data/esm.h"
#include "data/png.h"

namespace f3 {
namespace {

namespace fs = std::filesystem;

// Rayo contra triángulo (Möller-Trumbore), por las dos caras. Devuelve la distancia o -1
float rayTri(const float o[3], const float d[3], const float* a, const float* b, const float* c) {
    const float e1[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, e2[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
    const float p[3] = {d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2], d[0] * e2[1] - d[1] * e2[0]};
    const float det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
    if (std::fabs(det) < 1e-9f) return -1;
    const float inv = 1.0f / det;
    const float t0[3] = {o[0] - a[0], o[1] - a[1], o[2] - a[2]};
    const float u = (t0[0] * p[0] + t0[1] * p[1] + t0[2] * p[2]) * inv;
    if (u < 0 || u > 1) return -1;
    const float q[3] = {t0[1] * e1[2] - t0[2] * e1[1], t0[2] * e1[0] - t0[0] * e1[2], t0[0] * e1[1] - t0[1] * e1[0]};
    const float v = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) * inv;
    if (v < 0 || u + v > 1) return -1;
    const float t = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) * inv;
    return t > 0 ? t : -1;
}

void apply(const float m[16], const float* v, float o[3]) {
    for (int i = 0; i < 3; ++i) o[i] = m[i] * v[0] + m[4 + i] * v[1] + m[8 + i] * v[2] + m[12 + i];
}

// Un vértice con piel, como el shader: los cuatro pesos se normalizan
void skinned(const NifShape& s, const std::vector<float>& rows, size_t v, float o[3]) {
    const float* p = &s.rawPositions[v * 3];
    float sum = 0, r[12] = {};
    for (size_t k = 0; k < 4; ++k) {
        const float w = s.skin.vWeight[v * 4 + k];
        const size_t b = size_t(s.skin.vBone[v * 4 + k]) * 12;
        if (w <= 0 || b + 12 > rows.size()) continue;
        sum += w;
        for (size_t i = 0; i < 12; ++i) r[i] += rows[b + i] * w;
    }
    for (size_t i = 0; i < 3; ++i) o[i] = sum > 0 ? (r[i * 4] * p[0] + r[i * 4 + 1] * p[1] + r[i * 4 + 2] * p[2] + r[i * 4 + 3]) / sum : p[i];
}

// Los nombres del juego no siempre son UTF-8: lo que no es ASCII, por su número
std::string quoted(const std::string& s) {
    std::string out = "\"";
    for (const char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        if (c == '"' || c == '\\') out += '\\', out += ch;
        else if (c < 0x20 || c >= 0x7F) {
            char hex[8];
            std::snprintf(hex, sizeof hex, "\\u%04x", unsigned(c));
            out += hex;
        } else out += ch;
    }
    return out + "\"";
}

struct Json {
    std::string text = "{";
    void raw(const char* key, const std::string& value) {
        if (text.size() > 1) text += ",";
        text += "\"" + std::string(key) + "\":" + value;
    }
    void add(const char* key, const std::string& s) { raw(key, quoted(s)); }
    void add(const char* key, int n) { raw(key, std::to_string(n)); }
    void add(const char* key, bool b) { raw(key, b ? "true" : "false"); }
    void form(const char* key, uint32_t id) {
        char s[16];
        std::snprintf(s, sizeof s, "\"%08X\"", unsigned(id));
        raw(key, s);
    }
    void add(const char* key, const float* v, size_t n) {
        std::string s = "[";
        for (size_t i = 0; i < n; ++i) {
            char num[32];
            std::snprintf(num, sizeof num, "%s%.5g", i ? "," : "", std::isfinite(v[i]) ? double(v[i]) : 0.0);
            s += num;
        }
        raw(key, s + "]");
    }
};

std::string stamp(const char* format) {
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char s[40];
    std::strftime(s, sizeof s, format, &tm);
    return s;
}

std::string readKey(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::string s(80, '\0');
    in.read(&s[0], std::streamsize(s.size()));
    s.resize(size_t(in.gcount()));
    while (!s.empty() && std::strchr("\r\n \t", s.back())) s.pop_back();
    return s.size() == 64 && s.find_first_not_of("0123456789abcdef") == std::string::npos ? s : "";
}

}  // namespace

bool pickScene(const CellScene& scene, const float origin[3], const float dir[3], const std::function<PickPose(int)>& pose, RayPick& pick) {
    struct Touch { float t; int placement, shape; };
    std::vector<Touch> lights;
    float best = pick.dist;
    int placement = -1, shape = -1;
    std::vector<float> world;
    for (size_t pi = 0; pi < scene.placements.size(); ++pi) {
        const Placement& p = scene.placements[pi];
        if (p.hidden || p.model < 0 || size_t(p.model) >= scene.models.size()) continue;
        if (p.radius > 0) {  // con el mismo margen con que se pinta: animado, se sale de su esfera
            const float r = p.radius * 1.2f + 20;
            const float c[3] = {p.center[0] - origin[0], p.center[1] - origin[1], p.center[2] - origin[2]};
            const float t = c[0] * dir[0] + c[1] * dir[1] + c[2] * dir[2], d2 = c[0] * c[0] + c[1] * c[1] + c[2] * c[2] - t * t;
            if (d2 > r * r || t + r < 0 || t - r > best) continue;
        }
        const PickPose now = pose ? pose(int(pi)) : PickPose{};
        const NifModel& model = scene.models[size_t(p.model)];
        for (size_t si = 0; si < model.shapes.size(); ++si) {
            const NifShape& s = model.shapes[si];
            const FxShapeState* fx = now.fx && si < now.fx->size() ? &(*now.fx)[si] : nullptr;
            if (fx ? fx->hidden : s.startsHidden) continue;
            const NifXform* piece = now.pieces && si < now.pieces->size() ? &(*now.pieces)[si] : fx && fx->moved ? &fx->delta : nullptr;
            const std::vector<float>* bones = now.bones && si < now.bones->size() && !(*now.bones)[si].empty() ? &(*now.bones)[si] : nullptr;
            const size_t n = s.positions.size() / 3;
            if (bones && (!s.skinned || s.rawPositions.size() < n * 3 || s.skin.vBone.size() < n * 4 || s.skin.vWeight.size() < n * 4)) bones = nullptr;
            world.resize(n * 3);
            for (size_t v = 0; v < n; ++v) {
                float a[3], b[3];
                if (bones) skinned(s, *bones, v, a);
                else std::memcpy(a, &s.positions[v * 3], sizeof a);
                if (piece) piece->apply(a, b), std::memcpy(a, b, sizeof a);
                apply(p.m, a, &world[v * 3]);
            }
            const bool light = s.paintedShadow() || (s.alphaBlend && s.unlit);
            float near = -1;
            for (size_t i = 0; i + 2 < s.indices.size(); i += 3) {
                if (s.indices[i] >= n || s.indices[i + 1] >= n || s.indices[i + 2] >= n) continue;
                const float t = rayTri(origin, dir, &world[size_t(s.indices[i]) * 3], &world[size_t(s.indices[i + 1]) * 3], &world[size_t(s.indices[i + 2]) * 3]);
                if (t > 0 && t < best && (near < 0 || t < near)) near = t;
            }
            if (near < 0) continue;
            if (light) lights.push_back({near, int(pi), int(si)});
            else best = near, placement = int(pi), shape = int(si);
        }
    }
    std::sort(lights.begin(), lights.end(), [](const Touch& a, const Touch& b) { return a.t < b.t; });
    if (placement < 0) {
        if (lights.empty()) return false;
        best = lights[0].t, placement = lights[0].placement, shape = lights[0].shape;
    }
    pick.placement = placement, pick.shape = shape, pick.dist = best;
    pick.through.clear();
    for (const Touch& l : lights)
        if (l.t < best && pick.through.size() < 6) pick.through.push_back({l.placement, l.shape});
    return true;
}

void describe(const CellScene& scene, const EsmFile* esm, const RayPick& pick, BugMark& mark) {
    if (pick.placement < 0 || size_t(pick.placement) >= scene.placements.size()) return;
    const Placement& p = scene.placements[size_t(pick.placement)];
    const auto modelOf = [&](const Placement& q) { return size_t(q.model) < scene.modelKeys.size() ? scene.modelKeys[size_t(q.model)] : std::string(); };
    mark.hit = true;
    mark.actor = p.actor, mark.look = p.look;
    mark.ref = p.refId, mark.base = p.baseId;
    mark.model = modelOf(p);
    for (int i = 0; i < 3; ++i) {
        mark.at[i] = p.m[12 + i];
        for (int c = 0; c < 3; ++c) mark.rows[i * 3 + c] = p.m[c * 4 + i];
    }
    if (const Record* r = esm && p.baseId ? esm->byFormId(p.baseId) : nullptr) {
        mark.baseName = esm->editorId(*r);
        mark.baseType.assign(reinterpret_cast<const char*>(&r->type), 4);
    }
    const NifModel& model = scene.models[size_t(p.model)];
    mark.shape = pick.shape, mark.shapes = int(model.shapes.size());
    if (pick.shape >= 0 && size_t(pick.shape) < model.shapes.size()) {
        const NifShape& s = model.shapes[size_t(pick.shape)];
        mark.texture = s.diffuse, mark.shapeName = s.name;
        mark.alphaTest = s.alphaTest, mark.alphaBlend = s.alphaBlend, mark.doubleSided = s.doubleSided, mark.mirrored = s.mirrored;
    }
    mark.through.clear();
    for (const auto& [pi, si] : pick.through) mark.through.push_back(modelOf(scene.placements[size_t(pi)]) + " #" + std::to_string(si));
}

std::string markText(const BugMark& m) {
    char s[640];
    if (!m.hit) {
        std::snprintf(s, sizeof s, "nada a menos de %.0f, en %s; punto (%.0f, %.0f, %.0f)", double(m.dist), m.place.c_str(), double(m.point[0]), double(m.point[1]), double(m.point[2]));
    } else if (m.terrain) {
        std::snprintf(s, sizeof s, "terreno en %s, punto (%.0f, %.0f, %.0f), cuadrante %d", m.place.c_str(), double(m.point[0]), double(m.point[1]), double(m.point[2]), m.shape);
    } else {
        std::snprintf(s, sizeof s, "ref %08X, base %08X %s (%s), modelo %s, forma %d de %d (textura '%s'%s%s%s%s), en %s, objeto en (%.0f, %.0f, %.0f), punto (%.0f, %.0f, %.0f) a %.0f",
                      unsigned(m.ref), unsigned(m.base), m.baseName.c_str(), m.baseType.c_str(), m.model.c_str(), m.shape, m.shapes, m.texture.c_str(),
                      m.alphaTest ? ", recorte" : "", m.alphaBlend ? ", mezcla" : "", m.doubleSided ? ", dos caras" : "", m.mirrored ? ", espejo" : "", m.place.c_str(),
                      double(m.at[0]), double(m.at[1]), double(m.at[2]), double(m.point[0]), double(m.point[1]), double(m.point[2]), double(m.dist));
    }
    return s;
}

const std::vector<std::string>& BugMarks::kinds() {
    static const std::vector<std::string> all = {"GRAPHICS", "COLLISION", "ANIMATION", "QUEST", "OTHER"};
    return all;
}

bool BugMarks::unlock(const std::string& own, const std::string& shared) {
    dev_ = false;
    if (own.empty() || shared.empty()) return false;
    root_ = shared + "/marks";
    const fs::path mine = fs::u8path(own) / "port_dev.txt", left = fs::u8path(shared) / "port_dev.txt";
    std::error_code ec;
    if (const std::string key = readKey(left); !key.empty()) {
        {
            std::ofstream out(mine, std::ios::binary | std::ios::trunc);
            out << key;
        }
        if (readKey(mine) == key) fs::remove(left, ec);  // si no se ha guardado bien, se queda para la próxima
    }
    key_ = readKey(mine);
    return dev_ = !key_.empty();
}

bool BugMarks::begin() {
    std::error_code ec;
    if (folder_.empty()) {
        const std::string name = root_ + "/" + stamp("%Y-%m-%d_%H-%M-%S");
        std::string dir = name;
        for (int i = 2; fs::exists(fs::u8path(dir), ec); ++i) dir = name + "_" + std::to_string(i);
        if (!fs::create_directories(fs::u8path(dir), ec)) return false;
        folder_ = dir;
    }
    return true;
}

bool BugMarks::there(int number, const std::string& text) {
    return dev_ && write("{\"mark\":" + std::to_string(number) + ",\"there\":" + quoted(text) + "}");
}

bool BugMarks::keep(const std::string& name, const std::string& text) {
    if (!dev_ || !begin()) return false;
    std::ofstream out(fs::u8path(folder_ + "/" + name), std::ios::binary | std::ios::trunc);
    out << text;
    return bool(out);
}

bool BugMarks::write(const std::string& line) {
    if (!begin()) return false;
    std::ofstream out(fs::u8path(folder_ + "/marks.jsonl"), std::ios::binary | std::ios::app);
    out << line << "\n";
    out.flush();
    return bool(out);
}

std::string BugMarks::picturePath(int number) const {
    char name[32];
    std::snprintf(name, sizeof name, "/mark_%03d.png", number);
    return folder_ + name;
}

int BugMarks::add(const BugMark& m) {
    if (!dev_) return 0;
    const int number = next_;
    Json j;
    j.add("mark", number);
    j.add("kind", kind());
    j.add("when", stamp("%Y-%m-%d %H:%M:%S"));
    j.add("version", m.version);
    j.add("mode", m.mode);
    j.add("place", m.place);
    j.add("clock", m.clock);
    j.add("player", m.player, 3);
    j.add("from", m.origin, 3);
    j.add("dir", m.dir, 3);
    j.add("hit", m.hit);
    j.add("point", m.point, 3);
    j.add("dist", &m.dist, 1);
    if (m.hit) {
        j.add("terrain", m.terrain);
        j.add("actor", m.actor);
        j.form("ref", m.ref);
        j.form("base", m.base);
        j.add("baseName", m.baseName);
        j.add("baseType", m.baseType);
        j.add("model", m.model);
        j.add("look", m.look);
        j.add("shape", m.shape);
        j.add("shapes", m.shapes);
        j.add("shapeName", m.shapeName);
        j.add("texture", m.texture);
        j.add("at", m.at, 3);
        j.add("rows", m.rows, 9);
        j.add("alphaTest", m.alphaTest);
        j.add("alphaBlend", m.alphaBlend);
        j.add("doubleSided", m.doubleSided);
        j.add("mirrored", m.mirrored);
        std::string all = "[";
        for (const std::string& t : m.through) all += (all.size() > 1 ? "," : "") + quoted(t);
        j.raw("through", all + "]");
    }
    if (!write(j.text + "}")) return 0;
    ++next_;
    std::string what = !m.hit ? "nothing" : m.terrain ? "terrain" : !m.baseName.empty() ? m.baseName : m.model;
    marks_.push_back({number, kind() + ": " + what});
    return number;
}

void BugMarks::photo(int number, const Image& picture) {
    const bool there = std::any_of(marks_.begin(), marks_.end(), [&](const auto& m) { return m.first == number; });
    if (!there || picture.width <= 0 || picture.height <= 0 || picture.rgba.size() < size_t(picture.width) * size_t(picture.height) * 4) return;
    for (auto it = saving_.begin(); it != saving_.end();)  // las que ya han acabado
        it = it->second.wait_for(std::chrono::seconds(0)) == std::future_status::ready ? saving_.erase(it) : std::next(it);
    saving_[number] = std::async(std::launch::async, [path = picturePath(number), picture] {
        std::vector<uint8_t> rgb(size_t(picture.width) * size_t(picture.height) * 3);
        for (size_t i = 0; i * 3 < rgb.size(); ++i) std::memcpy(&rgb[i * 3], &picture.rgba[i * 4], 3);
        writePng(path, picture.width, picture.height, rgb);
    });
}

int BugMarks::undo() {
    if (marks_.empty()) return 0;
    const int number = marks_.back().first;
    if (!write("{\"mark\":" + std::to_string(number) + ",\"deleted\":true}")) return 0;
    marks_.pop_back();
    if (auto it = saving_.find(number); it != saving_.end()) it->second.wait(), saving_.erase(it);
    std::error_code ec;
    fs::remove(fs::u8path(picturePath(number)), ec);
    return number;
}

void BugMarks::wait() {
    for (auto& [n, f] : saving_) f.wait();
    saving_.clear();
}

}  // namespace f3
