#include "world/fx_burst.h"
#include "world/relief.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace f3 {
namespace {

constexpr float kWaitMax = 0.35f;   // s que espera uno pedido antes de estar leído su modelo
constexpr float kLifeMax = 14;      // s: por si algo no se apaga solo
constexpr float kLengthMax = 8;

float dot3(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
float len3(const float* a) { return std::sqrt(dot3(a, a)); }
void cross3(const float* a, const float* b, float* o) {
    o[0] = a[1] * b[2] - a[2] * b[1], o[1] = a[2] * b[0] - a[0] * b[2], o[2] = a[0] * b[1] - a[1] * b[0];
}
std::string withFolder(const std::string& path, const char* folder) {
    std::string key = BsaArchive::normalize(path);
    if (key.rfind(folder, 0) != 0) key = folder + key;
    return key;
}

}  // namespace

void aimMatrix(const float pos[3], const float dir[3], bool alongZ, float turn, float m[16]) {
    float f[3] = {dir[0], dir[1], dir[2]};
    float l = len3(f);
    if (l < 1e-4f) f[0] = f[1] = 0, f[2] = 1, l = 1;
    for (float& v : f) v /= l;
    float up[3] = {0, 0, 1}, x[3], z[3];
    if (std::fabs(f[2]) > 0.95f) up[1] = 1, up[2] = 0;
    cross3(f, up, x);
    l = len3(x);
    for (float& v : x) v /= l;
    cross3(x, f, z);
    const float c = std::cos(turn), s = std::sin(turn);
    float a[3], b[3];  // a, f y b forman una base a derechas (X, Y, Z)
    for (int k = 0; k < 3; ++k) a[k] = x[k] * c + z[k] * s, b[k] = z[k] * c - x[k] * s;
    for (int k = 0; k < 3; ++k) {
        m[k] = a[k];
        m[4 + k] = alongZ ? -b[k] : f[k];
        m[8 + k] = alongZ ? f[k] : b[k];
        m[12 + k] = pos[k];
    }
    m[3] = m[7] = m[11] = 0, m[15] = 1;
}

// ---------------------------------------------------------------- modelos

BurstFx::AddOns BurstFx::addOnsOf(const EsmFile& esm) {
    AddOns out;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("ADDN")) continue;
        subs.clear();
        if (!esm.subRecords(r, subs, scratch)) continue;
        int32_t index = -1;
        std::string model;
        for (const SubRecord& s : subs) {
            if (s.type == fourcc("DATA") && s.size >= 4) std::memcpy(&index, s.data, 4);
            else if (s.type == fourcc("MODL")) model.assign(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size));
        }
        if (index >= 0 && !model.empty()) out[index] = model;
    }
    return out;
}

BurstFx::BurstFx(const GameData& data, AddOns addOns) : data_(data), addOns_(std::move(addOns)) {
    scene.models.reserve(kMaxModels);  // SceneFx guarda punteros a los modelos
    models_.reserve(kMaxModels);
    slots_.reserve(kMaxSlots);
    scene.placements.reserve(kMaxSlots);
    pending_.reserve(16);
    lit_.reserve(kMaxLights + 1);
    fx_.setOnce(true);
}

BurstFx::~BurstFx() {
    if (job_.valid()) job_.wait();
}

int BurstFx::want(const std::string& path) {
    if (path.empty()) return -1;
    if (auto it = byPath_.find(path); it != byPath_.end()) return it->second;
    const std::string key = withFolder(path, "meshes\\");
    auto [it, fresh] = byKey_.try_emplace(key, -1);
    if (fresh && models_.size() < size_t(kMaxModels)) {
        it->second = int(models_.size());
        models_.emplace_back();
        models_.back().key = key;
        if (!background) adopt(read(data_, addOns_, it->second, key, wantImages, maxTexture, scene.textures));
    }
    byPath_[path] = it->second;
    return it->second;
}

BurstFx::Read BurstFx::read(const GameData& data, const AddOns& addOns, int model, std::string key, bool images, int maxTexture, std::vector<std::string> have) {
    Read r;
    r.model = model;
    std::vector<uint8_t> bytes;
    const size_t bare = key.find(kNearBullet);
    if (bare != std::string::npos) key.resize(bare);
    if (!data.read(key, bytes) || !loadNif(bytes.data(), bytes.size(), r.nif, nullptr, true)) return r;
    auto fx = std::make_shared<NifFx>();
    loadNifFx(bytes.data(), bytes.size(), r.nif, *fx, true);
    for (const NifAddOn& a : nifAddOns(bytes.data(), bytes.size(), r.nif)) {
        const auto it = addOns.find(a.index);
        std::vector<uint8_t> more;
        NifModel part;
        NifFx partFx;
        if (it == addOns.end() || !data.read(withFolder(it->second, "meshes\\"), more) ||
            !loadNif(more.data(), more.size(), part, nullptr, true) || !loadNifFx(more.data(), more.size(), part, partFx)) continue;
        // En el juego un mismo sistema sirve a veinte emisores: aquí cada uno guarda sitio solo para los suyos
        for (FxSystem& s : partFx.systems) {
            float most = 0;
            for (const FxEmitter& e : s.emitters) most += e.rate.valueOr(0, 0) * (e.life + e.lifeVar);
            s.maxParticles = std::min(s.maxParticles, std::clamp(int(most) + 4, 8, 96));
        }
        addFxAt(r.nif, *fx, a.node, part, partFx);
    }
    if (!fx->empty()) r.nif.fx = fx;
    auto texture = [&](const std::string& path) {
        if (path.empty()) return -1;
        const std::string k = withFolder(path, "textures\\");
        for (size_t i = 0; i < r.textures.size(); ++i) if (r.textures[i] == k) return int(i);
        r.textures.push_back(k);
        return int(r.textures.size()) - 1;
    };
    for (NifShape& s : r.nif.shapes) {
        // Las que no traen textura son bultos de trabajo (OrderedAlphaBound). Las de refracción ya no las carga loadNif
        if (s.diffuse.empty()) s.indices.clear();
        r.shapeTexture.push_back(s.indices.empty() ? -1 : texture(s.diffuse));
        if (!s.indices.empty()) texture(s.glow);  // su mapa de brillo (glowTexture lo busca por la ruta)
        if (!s.indices.empty()) texture(s.relief);
    }
    if (r.nif.fx) for (const FxSystem& s : r.nif.fx->systems) r.fxTexture.push_back(texture(s.texture));
    if (bare != std::string::npos)
        for (NifShape& s : r.nif.shapes) {
            if (!s.unlit) continue;
            float back = 1, wide = 0.1f;
            for (size_t i = 0; i < s.positions.size(); ++i)
                if (i % 3 == 1) back = std::max(back, -s.positions[i]);
                else wide = std::max(wide, std::fabs(s.positions[i]));
            for (size_t i = 0; i < s.positions.size(); ++i) s.positions[i] *= i % 3 == 1 ? std::min(1.0f, 7 / back) : std::min(1.0f, 0.5f / wide);
        }
    r.ok = r.nif.fx && !r.nif.fx->systems.empty();
    for (const NifShape& s : r.nif.shapes) r.ok |= !s.indices.empty();
    r.images.resize(r.textures.size());
    if (images && r.ok)
        for (size_t i = 0; i < r.textures.size(); ++i)
            if (std::find(have.begin(), have.end(), r.textures[i]) == have.end() && data.read(r.textures[i], bytes))
                decodeSceneTexture(r.textures[i], bytes, r.images[i], maxTexture);
    return r;
}

void BurstFx::adopt(Read r) {
    Model& m = models_[size_t(r.model)];
    if (!r.ok) { m.state = Model::kNone; return; }
    std::vector<int> index(r.textures.size());
    for (size_t i = 0; i < r.textures.size(); ++i) {
        auto it = std::find(scene.textures.begin(), scene.textures.end(), r.textures[i]);
        index[i] = int(it - scene.textures.begin());
        if (it != scene.textures.end()) continue;
        scene.textures.push_back(r.textures[i]);
        images.push_back(std::move(r.images[i]));
    }
    for (int& t : r.shapeTexture) if (t >= 0) t = index[size_t(t)];
    for (int& t : r.fxTexture) if (t >= 0) t = index[size_t(t)];
    float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
    for (const NifShape& s : r.nif.shapes) {
        if (s.indices.empty()) continue;
        for (size_t i = 0; i < s.positions.size(); ++i) lo[i % 3] = std::min(lo[i % 3], s.positions[i]), hi[i % 3] = std::max(hi[i % 3], s.positions[i]);
    }
    if (r.nif.fx) {
        if (lo[0] > hi[0]) for (int k = 0; k < 3; ++k) lo[k] = hi[k] = 0;
        m.tail = std::max(0.0f, -lo[1]);
        fxBounds(r.nif, *r.nif.fx, lo, hi);
        m.length = std::min(r.nif.fx->length, kLengthMax);
    } else m.tail = std::max(0.0f, -lo[1]);
    float half[3];
    for (int k = 0; k < 3; ++k) m.center[k] = 0.5f * (lo[k] + hi[k]), half[k] = 0.5f * (hi[k] - lo[k]);
    m.radius = std::min(len3(half), 4000.0f);
    if (const int n = r.nif.findNode("BeamEnd"); n >= 0) m.beam = len3(r.nif.nodes[size_t(n)].world.t);
    m.index = int(scene.models.size());
    scene.models.push_back(std::move(r.nif));
    scene.modelKeys.push_back(m.key);
    scene.shapeTexture.push_back(std::move(r.shapeTexture));
    scene.fxTexture.push_back(std::move(r.fxTexture));
    scene.modelRig.push_back(-1);
    m.state = Model::kRead;
    if (!upload) ready(m);
}

void BurstFx::ready(Model& m) {
    m.state = Model::kReady;
    if (slots_.size() < size_t(kMaxSlots)) addSlot(int(&m - models_.data()));  // su memoria, ya, y no al disparar
}

// Un paso de la lectura en otro hilo: recoge lo leído, pide el siguiente y sube uno a la GPU
void BurstFx::pump() {
    if (job_.valid() && job_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) adopt(job_.get());
    if (background && !job_.valid()) {
        int next = -1;
        for (const Pending& p : pending_) if (models_[size_t(p.model)].state == Model::kQueued) { next = p.model; break; }
        for (size_t i = 0; i < models_.size() && next < 0; ++i) if (models_[i].state == Model::kQueued) next = int(i);
        if (next >= 0) {
            models_[size_t(next)].state = Model::kReading;
            job_ = std::async(std::launch::async, read, std::cref(data_), std::cref(addOns_), next, models_[size_t(next)].key, wantImages, maxTexture, scene.textures);
        }
    }
    for (Model& m : models_)
        if (m.state == Model::kRead) {
            if (!upload || upload(m.index)) ready(m);
            break;
        }
}

bool BurstFx::hasArt(int model) const { return model >= 0 && models_[size_t(model)].state != Model::kNone; }
int BurstFx::modelsReady() const { return int(std::count_if(models_.begin(), models_.end(), [](const Model& m) { return m.state == Model::kReady; })); }
int BurstFx::modelsWaiting() const { return int(std::count_if(models_.begin(), models_.end(), [](const Model& m) { return m.state < Model::kReady; })); }

// ---------------------------------------------------------------- puestos

int BurstFx::addSlot(int model) {
    Model& m = models_[size_t(model)];
    const int i = int(slots_.size());
    slots_.emplace_back();
    slots_.back().model = model;
    Placement p{};
    p.model = m.index;
    p.m[0] = p.m[5] = p.m[10] = p.m[15] = 1;
    p.hidden = true;
    scene.placements.push_back(p);
    m.slots.push_back(i);
    return i;
}

const BurstFx::Slot* BurstFx::slot(Handle h) const {
    const size_t i = size_t(h & 0xFF);
    if (!i || i > slots_.size()) return nullptr;
    const Slot& s = slots_[i - 1];
    return s.on && s.generation == uint8_t(h >> 8) ? &s : nullptr;
}

void BurstFx::end(int i) {
    slots_[size_t(i)].on = false;
    scene.placements[size_t(i)].hidden = true;
}

BurstFx::Handle BurstFx::launch(int model, const float m[16], const BurstSpec& spec) {
    if (model < 0) return 0;
    Model& M = models_[size_t(model)];
    if (M.state == Model::kNone) return 0;
    if (M.state != Model::kReady) {
        if (pending_.size() >= 16 || spec.loop) return 0;
        Pending p;
        p.model = model, p.spec = spec;
        std::memcpy(p.m, m, sizeof(p.m));
        pending_.push_back(p);
        return 0;
    }
    int use = -1;
    for (int i : M.slots) if (!slots_[size_t(i)].on) { use = i; break; }
    if (use < 0 && int(M.slots.size()) < kMaxPerModel && slots_.size() < size_t(kMaxSlots)) use = addSlot(model);
    if (use < 0) {
        for (int i : M.slots) if (use < 0 || slots_[size_t(i)].order < slots_[size_t(use)].order) use = i;
        if (use < 0) return 0;  // sin sitio para el primero de este modelo
    }
    if (active() >= kMaxActive && !slots_[size_t(use)].on) {
        int oldest = -1;
        for (size_t i = 0; i < slots_.size(); ++i)
            if (slots_[i].on && !slots_[i].spec.loop && (oldest < 0 || slots_[i].order < slots_[size_t(oldest)].order)) oldest = int(i);
        if (oldest >= 0) end(oldest);
    }
    Slot& s = slots_[size_t(use)];
    s.on = true, s.off = false;
    if (!++s.generation) s.generation = 1;
    s.spec = spec;
    std::memcpy(s.m, m, sizeof(s.m));
    s.age = 0;
    s.order = ++order_;
    // Sin duración: hasta que acaba lo que trae el modelo. Con ella, tampoco se corta a medias
    if (spec.speed > 0) s.emit = std::max(0.01f, spec.travel / spec.speed);
    else if (spec.hold > 0) s.emit = spec.whole ? std::max(spec.hold, M.length) : spec.hold;
    else s.emit = M.length > 0 ? M.length : 0.5f;
    place(use);
    scene.placements[size_t(use)].hidden = false;
    fx_.launch(scene, use, clock_);
    return Handle(use + 1) | Handle(s.generation) << 8;
}

void BurstFx::place(int i) {
    Slot& s = slots_[size_t(i)];
    const Model& M = models_[size_t(s.model)];
    Placement& p = scene.placements[size_t(i)];
    std::memcpy(p.m, s.m, sizeof(p.m));
    if (s.spec.speed > 0) {
        float head = std::min(s.spec.travel, s.age * s.spec.speed);
        if (s.spec.stretch && M.tail > 1) {
            // La cola no sale por detrás del cañón, y al llegar la punta aún se ve entrar el resto
            const float run = s.age * s.spec.speed + std::min(M.tail, s.spec.travel) * 0.5f;
            head = std::min(s.spec.travel, run);
            const float k = std::max(0.02f, (head - std::clamp(run - M.tail, 0.0f, s.spec.travel)) / M.tail);
            for (int r = 0; r < 3; ++r) p.m[4 + r] *= k;
        }
        for (int r = 0; r < 3; ++r) p.m[12 + r] += s.m[4 + r] * head;
    } else if (s.spec.length > 0 && M.beam > 1) {
        for (int r = 0; r < 3; ++r) p.m[4 + r] *= s.spec.length / M.beam;
    }
    float big = 0;
    for (int c = 0; c < 3; ++c) big = std::max(big, len3(&p.m[c * 4]));
    for (int r = 0; r < 3; ++r) p.center[r] = p.m[r] * M.center[0] + p.m[4 + r] * M.center[1] + p.m[8 + r] * M.center[2] + p.m[12 + r];
    p.radius = M.radius * big;
}

bool BurstFx::alive(Handle h) const { return slot(h) != nullptr; }
int BurstFx::active() const { return int(std::count_if(slots_.begin(), slots_.end(), [](const Slot& s) { return s.on; })); }
void BurstFx::move(Handle h, const float m[16]) {
    if (!slot(h)) return;
    const int i = int(h & 0xFF) - 1;
    std::memcpy(slots_[size_t(i)].m, m, sizeof(float) * 16);
    place(i);
}
void BurstFx::stop(Handle h) {
    if (const Slot* s = slot(h); s && !s->off) {
        const int i = int(h & 0xFF) - 1;
        slots_[size_t(i)].off = true;
        fx_.stop(i);
    }
}
BurstFx::Handle BurstFx::running(int model, uint32_t owner) const {
    if (model < 0) return 0;
    for (int i : models_[size_t(model)].slots) {
        const Slot& s = slots_[size_t(i)];
        if (s.on && !s.off && s.spec.owner == owner) return Handle(i + 1) | Handle(s.generation) << 8;
    }
    return 0;
}
void BurstFx::extend(Handle h, float hold) {
    if (slot(h)) slots_[size_t(h & 0xFF) - 1].emit = slots_[size_t(h & 0xFF) - 1].age + hold;
}
bool BurstFx::recent(int model, const float pos[3], float radius, float seconds) const {
    if (model < 0) return false;
    for (int i : models_[size_t(model)].slots) {
        const Slot& s = slots_[size_t(i)];
        const float d[3] = {s.m[12] - pos[0], s.m[13] - pos[1], s.m[14] - pos[2]};
        if (s.on && s.age < seconds && dot3(d, d) < radius * radius) return true;
    }
    return false;
}

void BurstFx::follow(const std::function<bool(uint32_t, float[16])>& f) {
    for (size_t i = 0; i < slots_.size(); ++i) {
        Slot& s = slots_[i];
        if (!s.on || s.off || !s.spec.owner) continue;
        if (f(s.spec.owner, s.m)) place(int(i));
        else s.spec.owner = 0;
    }
}

void BurstFx::light(const PointLight& L, float hold, float fade, Handle follow) {
    int use = 0;
    for (int i = 0; i < kMaxLights; ++i) {
        if (!flashes_[i].on) { use = i; break; }
        // Sin sitio: la que menos se va a echar de menos
        if (flashes_[i].hold + flashes_[i].fade - flashes_[i].age < flashes_[use].hold + flashes_[use].fade - flashes_[use].age) use = i;
    }
    flashes_[use] = {L, hold, fade, 0, follow, true};
}

void BurstFx::setLamp(const PointLight* lamp) {
    if (lampOn_ && !lit_.empty()) lit_.pop_back();
    lampOn_ = lamp != nullptr;
    if (lampOn_) lit_.push_back(lamp_ = *lamp);
}

// ---------------------------------------------------------------- cada fotograma

void BurstFx::tick(float dt) {
    pump();
    clock_ += dt;
    owed_ += dt;
    for (size_t i = 0; i < pending_.size();) {
        Pending& p = pending_[i];
        const Model::State st = models_[size_t(p.model)].state;
        if (st == Model::kReady) {
            const Pending now = p;
            pending_.erase(pending_.begin() + long(i));
            launch(now.model, now.m, now.spec);
        } else if (st == Model::kNone || (p.age += dt) > kWaitMax) pending_.erase(pending_.begin() + long(i));
        else ++i;
    }
    for (size_t i = 0; i < slots_.size(); ++i) {
        Slot& s = slots_[i];
        if (!s.on) continue;
        s.age += dt;
        if (s.spec.speed > 0) place(int(i));
        if (!s.off && !s.spec.loop) {
            if (s.spec.fade > 0 && s.age > s.emit) fx_.setAlpha(int(i), std::max(0.0f, 1 - (s.age - s.emit) / s.spec.fade));
            if (s.age >= s.emit + s.spec.fade) s.off = true, fx_.stop(int(i));
        }
        if ((s.off && !fx_.alive(int(i))) || (!s.spec.loop && s.age > kLifeMax)) end(int(i));
    }
    lit_.clear();
    for (Flash& f : flashes_) {
        if (!f.on) continue;
        f.age += dt;
        const float k = f.age <= f.hold ? 1.0f : 1 - (f.age - f.hold) / std::max(1e-3f, f.fade);
        const Slot* s = f.follow ? slot(f.follow) : nullptr;
        if (k <= 0 || (f.follow && (!s || s->off))) { f.on = false; continue; }
        lit_.push_back(f.light);
        if (s) std::memcpy(lit_.back().pos, &scene.placements[size_t(f.follow & 0xFF) - 1].m[12], 12);
        for (int c = 0; c < 3; ++c) lit_.back().color[c] *= k, lit_.back().colorG[c] *= k;
    }
    if (lampOn_) lit_.push_back(lamp_);
}

void BurstFx::update(const FxView& view, FxFrame& frame, const SceneFx::TextureOf& texture) {
    FxView v = view;
    v.time = clock_;
    v.dt = owed_;
    owed_ = 0;
    for (size_t i = 0; i < slots_.size(); ++i) {
        const Slot& s = slots_[i];
        if (!s.on || s.spec.soften <= 0) continue;
        const float d[3] = {s.m[12] - view.eye[0], s.m[13] - view.eye[1], s.m[14] - view.eye[2]};
        const float k = std::min(1.0f, std::sqrt(dot3(d, d)) / s.spec.soften);
        fx_.setAlpha(int(i), std::max(0.06f, k * k * k));  // al cubo: son muchas capas una encima de otra
    }
    // Con su propio tope: si gastara del de los demás efectos, en un tiroteo se apagaría el humo de lo lejos
    const int others = frame.budget;
    frame.budget = kFxMaxParticles;
    fx_.update(scene, v, frame, texture, nullptr);
    frame.budget = others;
}

void BurstFx::clear() {
    for (size_t i = 0; i < slots_.size(); ++i) if (slots_[i].on) end(int(i));
    for (Flash& f : flashes_) f.on = false;
    pending_.clear();
    lit_.clear();
    lampOn_ = false;  // la vista la vuelve a poner en su siguiente fotograma
}

// ---------------------------------------------------------------- marcas

void BurstMarks::add(const std::string* texture, const float pos[3], const float normal[3], float width, float height, float turn,
                     const float color[3], int tile, const Ground& ground) {
    if (!texture || texture->empty() || width <= 0) return;
    Mark& k = marks_[next_];
    next_ = (next_ + 1) % kMax;
    count_ = std::min(count_ + 1, kMax);
    float m[16];
    aimMatrix(pos, normal, true, turn, m);
    k.texture = texture;
    k.age = 0;
    k.tile = tile;
    k.reach = std::max(width, height) * 0.5f;
    std::memcpy(k.pos, pos, sizeof(k.pos));
    std::memcpy(k.normal, &m[8], sizeof(k.normal));
    std::memcpy(k.color, color, sizeof(k.color));
    for (int c = 0; c < 3; ++c) k.x[c] = m[c] * width * 0.5f, k.y[c] = m[4 + c] * height * 0.5f;
    // Una quemadura de cuatro metros no puede ir en plano sobre un suelo con cuestas
    k.big = width > 60 && k.normal[2] > 0.7f && ground;
    if (!k.big) return;
    for (int j = 0; j <= kGrid; ++j)
        for (int i = 0; i <= kGrid; ++i) {
            const float u = 2.0f * float(i) / kGrid - 1, v = 2.0f * float(j) / kGrid - 1;
            const float at[3] = {pos[0] + k.x[0] * u + k.y[0] * v, pos[1] + k.x[1] * u + k.y[1] * v, pos[2] + k.x[2] * u + k.y[2] * v};
            float z;
            k.lift[j * (kGrid + 1) + i] = ground(at[0], at[1], at[2], z) ? z - at[2] : 0.0f;
        }
}

void BurstMarks::tick(float dt) {
    for (int i = 0; i < count_; ++i) marks_[i].age += dt;
}

void BurstMarks::build(const float eye[3], const float fwd[3], const CellScene* light, FxFrame& frame,
                       const std::function<uint32_t(const std::string&)>& texture) const {
    FxView view;
    std::memcpy(view.eye, eye, sizeof(view.eye));
    std::memcpy(view.fwd, fwd, sizeof(view.fwd));
    frame.begin(view);
    float tint[3] = {0.7f, 0.7f, 0.7f};
    if (light) for (int c = 0; c < 3; ++c) tint[c] = std::clamp(light->ambientG[c] + 0.6f * light->directionalG[c], 0.08f, 1.0f);
    for (int q = 0; q < count_; ++q) {
        const Mark& k = marks_[(next_ + kMax - count_ + q) % kMax];  // de la más antigua a la más nueva
        if (k.age >= kLife) continue;
        const float d[3] = {k.pos[0] - eye[0], k.pos[1] - eye[1], k.pos[2] - eye[2]};
        const float far2 = dot3(d, d);
        if (far2 > 5000.0f * 5000.0f || dot3(d, fwd) < -k.reach - 100) continue;
        const uint32_t id = texture(*k.texture);
        if (!id) continue;
        const float a = std::min(1.0f, (kLife - k.age) / kFade);
        uint8_t col[4];
        for (int c = 0; c < 3; ++c) col[c] = uint8_t(std::lround(std::clamp(k.color[c] * tint[c], 0.0f, 1.0f) * 255));
        col[3] = uint8_t(std::lround(a * 255));
        const float u0 = k.tile < 0 ? 0 : 0.5f * float(k.tile & 1), v0 = k.tile < 0 ? 0 : 0.5f * float(k.tile >> 1), size = k.tile < 0 ? 1.0f : 0.5f;
        const int n = k.big ? kGrid : 1;
        if (frame.batches.empty() || frame.batches.back().texture != id) frame.batches.push_back({id, 6, 7, uint32_t(frame.vertices.size() / 4), 0});
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                for (int c = 0; c < 4; ++c) {
                    const int gi = i + (c == 1 || c == 2), gj = j + (c >= 2);
                    const float s = float(gi) / float(n), t = float(gj) / float(n);
                    FxVertex o;
                    for (int r = 0; r < 3; ++r) o.pos[r] = d[r] + k.normal[r] * 0.4f + k.x[r] * (2 * s - 1) + k.y[r] * (2 * t - 1);
                    if (k.big) o.pos[2] += k.lift[gj * (kGrid + 1) + gi];
                    o.uv[0] = u0 + s * size, o.uv[1] = v0 + (1 - t) * size;
                    std::memcpy(o.color, col, sizeof(o.color));
                    frame.vertices.push_back(o);
                }
                ++frame.batches.back().quads;
            }
    }
}

}  // namespace f3
