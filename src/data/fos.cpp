#include "data/fos.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>

#include "data/esm.h"
#include "world/esm_text.h"

namespace f3 {
namespace {

constexpr uint32_t kPlayerRef = 0x14, kPlayerBase = 0x7;
constexpr size_t kMaxText = 4096;

bool plausible(float v) { return std::isfinite(v) && std::fabs(v) < 1e7f; }

}  // namespace

void FosReader::copy(void* to, size_t n) const { std::memcpy(to, p_, n); }

uint32_t FosReader::count() {
    if (!take(1)) return 0;
    uint32_t n = 0;
    switch (*p_ & 3) {
        case 0: n = raw<uint8_t>(); break;
        case 1: n = raw<uint16_t>(); break;
        case 2: n = raw<uint32_t>(); break;
        default: bad_ = true; return 0;
    }
    n >>= 2;
    bar();
    if (n > left()) bad_ = true;  // cada elemento ocupa al menos un byte
    return bad_ ? 0 : n;
}

std::string FosReader::text() {
    const uint16_t n = get<uint16_t>();
    if (!n || n > kMaxText || !take(n)) {
        if (n) bad_ = true;
        return {};
    }
    std::string s = gameTextToUtf8(p_, n);
    p_ += n;
    bar();
    return bad_ ? std::string() : s;
}

// ------------------------------------------------------------------ fichero

uint32_t FosFile::form(uint32_t ref) const {
    const uint32_t v = ref & 0x3FFFFF;
    switch (ref >> 22) {
        case 0: return v && v <= ids_.size() ? ids_[v - 1] : 0;
        case 1: return v;
        case 2: return 0xFF000000u | v;
        default: return 0;
    }
}

bool FosFile::open(const std::vector<uint8_t>& bytes, std::string* error) {
    auto fail = [&](const char* e) {
        if (error) *error = e;
        return false;
    };
    bytes_ = &bytes;
    if (bytes.size() < 64 || std::memcmp(bytes.data(), "FO3SAVEGAME", 11)) return fail("no es una partida de Fallout 3 de PC");
    FosReader r(*this, bytes.data(), bytes.size());
    r.skip(11);
    const uint32_t head = r.raw<uint32_t>();
    const size_t first = r.at();
    // Unas versiones llevan el idioma (64 letras) detrás del primer número y otras no: la que cuadre
    bool good = false;
    size_t end = 0;
    for (int language = 0; language < 2 && !good; ++language) {
        r.seek(first);
        r.get<uint32_t>();
        if (language) r.skip(64), r.bar();
        const uint32_t w = r.get<uint32_t>(), h = r.get<uint32_t>();
        r.get<uint32_t>();  // número de la partida
        player = r.text(), title = r.text();
        level = int(r.get<uint32_t>());
        place = r.text();
        const std::string time = r.text();
        good = r.ok() && w && h && w <= 4096 && h <= 4096 && level > 0 && level < 1000;
        shotW = int(w), shotH = int(h);
        end = r.at();
        int hh = 0, mm = 0, ss = 0;
        if (std::sscanf(time.c_str(), "%d%*c%d%*c%d", &hh, &mm, &ss) >= 2) played = hh * 3600.0 + mm * 60.0 + ss;
    }
    if (!good) return fail("la cabecera de la partida no se entiende");
    if (first + head >= end && first + head < bytes.size() && head < 0x10000) end = first + head;
    head_ = end;
    r.seek(end);
    const size_t px = size_t(shotW) * size_t(shotH) * 3;
    shot = bytes.data() + end;
    r.skip(px);
    formVersion = r.raw<uint8_t>();
    const uint32_t info = r.raw<uint32_t>();
    const size_t names = r.at();
    if (!r.ok()) return fail("la partida está cortada");
    const int n = r.get<uint8_t>();
    plugins.clear();
    for (int i = 0; i < n; ++i) plugins.push_back(r.text());
    if (!r.ok() || plugins.empty()) return fail("la lista de plugins de la partida no se entiende");
    table_ = names + info;
    return true;
}

bool FosFile::read(const EsmFile& esm, std::string* error) {
    auto fail = [&](const char* e) {
        if (error) *error = e;
        return false;
    };
    const std::vector<uint8_t>& b = *bytes_;
    FosReader t(*this, b.data(), b.size());
    t.seek(table_);
    uint32_t idsAt = t.raw<uint32_t>();
    t.raw<uint32_t>();
    const uint32_t data1 = t.raw<uint32_t>(), changed = t.raw<uint32_t>();
    t.raw<uint32_t>();
    const uint32_t count1 = t.raw<uint32_t>();
    t.raw<uint32_t>();
    const uint32_t count = t.raw<uint32_t>();
    if (!t.ok()) return fail("la partida está cortada");
    // Los formID de la lista van en el orden de carga del PC
    std::vector<int> order;
    for (const std::string& p : plugins) order.push_back(esm.pluginIndex(p));
    if (order[0] != 0) return fail("la partida no es de Fallout3.esm");
    ids_.clear();
    t.seek(idsAt);
    const uint32_t n = t.raw<uint32_t>();
    if (!t.ok() || size_t(n) * 4 > t.left()) return fail("la lista de objetos de la partida está cortada");
    ids_.reserve(n);
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t id = t.raw<uint32_t>(), file = id >> 24;
        if (file == 0xFF) ids_.push_back(id);
        else ids_.push_back(file < order.size() && order[file] >= 0 ? uint32_t(order[file]) << 24 | (id & 0xFFFFFF) : 0);
    }

    t.seek(data1);
    for (uint32_t i = 0; i < count1 && t.ok(); ++i) {
        const uint32_t type = t.raw<uint32_t>(), size = t.raw<uint32_t>();
        if (size > t.left()) return fail("los datos globales de la partida están cortados");
        FosReader g(*this, b.data() + t.at(), size);
        t.skip(size);
        if (type == 0) {
            const uint32_t k = g.get<uint32_t>();
            for (uint32_t j = 0; j < k && j < 256 && g.ok(); ++j) {
                const uint32_t v = g.get<uint32_t>();
                if (g.ok()) stats.push_back(v);
            }
        } else if (type == 1) {
            g.get<uint32_t>();
            const uint32_t w = g.ref();
            g.get<int32_t>(), g.get<int32_t>();
            const uint32_t c = g.ref();
            float p[3];
            for (float& x : p) x = g.raw<float>();
            g.bar();
            if (g.ok() && plausible(p[0]) && plausible(p[1]) && plausible(p[2])) world = w, cell = c, std::memcpy(pos, p, sizeof pos);
        } else if (type == 3) {
            const uint32_t k = g.count();
            for (uint32_t j = 0; j < k && g.ok(); ++j) {
                const uint32_t id = g.ref();
                const float v = g.get<float>();
                if (g.ok() && id && std::isfinite(v)) globals.push_back({id, v});
            }
        }
    }

    t.seek(changed);
    forms.reserve(std::min<uint32_t>(count, 200000));
    for (uint32_t i = 0; i < count; ++i) {
        FosForm f;
        f.at = t.at();
        f.id = t.rawRef();
        f.flags = t.raw<uint32_t>();
        const uint8_t kind = t.raw<uint8_t>();
        f.type = kind & 0x3F;
        f.version = t.raw<uint8_t>();
        const int width = kind >> 6;
        f.size = width == 0 ? t.raw<uint8_t>() : width == 1 ? t.raw<uint16_t>() : t.raw<uint32_t>();
        if (width == 3 || !t.ok() || f.size > t.left()) return fail("las formas cambiadas de la partida no se entienden");
        f.data = b.data() + t.at();
        t.skip(f.size);
        if (f.id) forms.push_back(f);
        else ++missing;
    }
    return true;
}

// ------------------------------------------------------------------ trozos comunes

void readFosVars(FosReader& r, int version, FosVars& out) {
    const uint32_t n = r.count();
    for (uint32_t i = 0; i < n && r.ok(); ++i) {
        out.starts.push_back(r.at());
        const uint32_t id = r.get<uint32_t>();
        const double v = id >> 31 ? double(r.ref()) : r.get<double>();
        if (r.ok() && std::isfinite(v)) out.values.push_back({id & 0x7FFFFFFF, v});
    }
    out.tail = r.at();
    if (r.get<uint8_t>()) r.skip(8), r.bar();
    if (version >= 0x15) r.get<uint8_t>();
}

void readFosExtras(FosReader& r, int version, FosExtras& out) {
    const uint32_t n = r.count();
    auto refs = [&] { for (uint32_t k = r.count(); k && r.ok(); --k) r.ref(); };
    for (uint32_t i = 0; i < n && r.ok(); ++i) {
        const size_t from = r.at();
        out.last = r.get<uint8_t>();
        out.parts.push_back({uint8_t(out.last), from});
        switch (out.last) {
            case 0x0D: out.vars.script = r.ref(); readFosVars(r, version, out.vars); out.hasVars = r.ok(); break;
            case 0x16: case 0x17: out.worn = true; break;
            case 0x1F: case 0x3E: break;  // sin datos
            case 0x18: r.ref(); r.skip(12); r.bar(); r.get<uint32_t>(); break;
            case 0x19: r.ref(); r.ref(); r.get<uint32_t>(); r.get<uint8_t>(); r.get<uint8_t>(); r.get<uint8_t>(); break;
            case 0x1B: for (uint32_t k = r.count(); k && r.ok(); --k) r.ref(), r.get<uint8_t>(); break;
            case 0x1D: case 0x7C: refs(); break;
            case 0x1E: case 0x54: case 0x60: r.get<uint32_t>(); break;
            case 0x21: out.owner = r.ref(); break;
            case 0x1A: case 0x1C: case 0x22: case 0x39: case 0x3C: case 0x3F: case 0x46: case 0x49: case 0x55: case 0x6C: case 0x74: case 0x89: r.ref(); break;
            case 0x23: r.get<int32_t>(); break;
            case 0x24: out.count = r.get<int16_t>(); break;
            case 0x25: out.healthAt = r.at(); out.health = r.get<float>(); break;
            case 0x26: case 0x4A: case 0x4E: case 0x8D: r.get<uint8_t>(); break;
            case 0x27: case 0x28: case 0x30: case 0x5C: case 0x5D: r.get<float>(); break;
            case 0x2A:
                out.lockLevel = r.get<uint8_t>(), out.lockFlags = r.get<uint8_t>(), out.lockKey = r.ref();
                if (version >= 0x10) r.get<uint32_t>(), r.get<uint32_t>();
                out.hasLock = r.ok();
                break;
            case 0x2B: r.skip(12); r.bar(); r.skip(12); r.bar(); r.get<uint8_t>(); r.ref(); break;
            case 0x2C: { const int v = r.get<uint8_t>(); if (r.ok()) out.marker = v; break; }
            case 0x2E: {
                out.base = r.ref();
                r.ref();
                if (r.get<uint32_t>()) r.fail();  // la base cambiada por dentro: hay que saber de qué tipo es
                break;
            }
            case 0x2F: r.get<uint32_t>(); r.get<uint8_t>(); break;
            case 0x33: r.ref(); r.ref(); r.ref(); break;
            case 0x35: for (uint32_t k = r.count(); k && r.ok(); --k) r.get<uint32_t>(), r.get<uint32_t>(); break;
            case 0x45: for (uint32_t k = r.count(); k && r.ok(); --k) r.get<float>(); break;
            case 0x4D: r.text(); for (int k = 0; k < 5; ++k) r.get<uint8_t>(); for (int k = 0; k < 4; ++k) r.ref(); break;
            case 0x50: r.get<uint8_t>(); r.get<uint8_t>(); break;
            case 0x56: out.objectHealth = r.get<float>(); break;
            case 0x5B: r.ref(); r.get<uint32_t>(); break;
            case 0x5E:
                for (uint32_t k = r.count(); k && r.ok(); --k) {
                    const uint32_t f = r.ref();
                    const int rank = r.get<int8_t>();
                    if (r.ok() && f) out.factions.push_back({f, rank});
                }
                out.hasFactions = r.ok();
                break;
            case 0x5F:
                r.get<uint16_t>(); r.get<uint32_t>(); r.get<uint32_t>(); r.get<uint8_t>(); r.ref();
                for (uint32_t k = r.count(); k && r.ok(); --k) {
                    for (int j = 0; j < (version >= 0x10 ? 4 : 3); ++j) r.get<uint8_t>();
                    refs();
                }
                break;
            case 0x6E: r.ref(); r.get<int32_t>(); break;
            case 0x73: for (uint32_t k = r.count(); k && r.ok(); --k) r.ref(), r.get<int32_t>(), r.get<float>(); break;
            case 0x75: r.ref(); r.ref(); r.get<uint8_t>(); break;
            case 0x8B: r.skip(12); r.bar(); r.ref(); r.get<uint32_t>(); r.get<uint8_t>(); break;
            case 0x92: r.get<uint32_t>(); r.get<uint32_t>(); break;
            default: r.fail();
        }
    }
    out.whole = r.ok();
}

bool readFosItems(FosReader& r, int version, std::vector<FosItem>& out) {
    const uint32_t n = r.count();
    for (uint32_t i = 0; i < n && r.ok(); ++i) {
        FosItem it;
        it.from = r.at();
        it.form = r.ref();
        it.delta = r.get<int32_t>();
        for (uint32_t k = r.count(); k && r.ok(); --k) {
            FosExtras e;
            const size_t from = r.at();
            readFosExtras(r, version, e);
            it.stacks.push_back({e.count > 0 ? e.count : 1, e.health, e.worn, from, r.at(), e.healthAt});
        }
        it.to = r.at();
        if (r.ok()) out.push_back(std::move(it));
    }
    return r.ok();
}

// ------------------------------------------------------------------ referencias

namespace {

void readPlace(FosReader& r, const FosForm& x, FosRef& out) {
    auto where = [&] {
        for (float& v : out.pos) v = r.raw<float>();
        for (float& v : out.rot)
            if (v = r.raw<float>(); v == std::numeric_limits<float>::max()) v = 0;  // sin decir: muchos personajes
        for (int i = 0; i < 3; ++i)
            if (!plausible(out.pos[i]) || !plausible(out.rot[i])) r.fail();
    };
    if (x.created()) {
        out.place[0] = out.place[1] = r.rawRef();
        where();
        r.raw<uint8_t>();
        out.base = r.ref();
    } else if (x.has(3)) {
        out.place[0] = r.rawRef();
        where();
        out.place[1] = r.rawRef();
        r.raw<int16_t>();
        r.get<int16_t>();
    } else if (x.has(1) || x.has(2)) {
        out.place[0] = out.place[1] = r.rawRef();
        where();
        r.bar();
    } else {
        return;
    }
    if (x.has(2)) r.skip(r.count());
    out.moved = r.ok();
}

void readBody(FosReader& r, const FosForm& x, FosRef& out) {
    const bool actor = x.type != FosForm::kRefr;
    out.at.flags = r.at();
    if (x.has(0)) out.flags = r.get<uint32_t>(), out.hasFlags = r.ok();
    out.at.scale = r.at();
    if (x.has(4)) out.scale = r.get<float>(), out.hasScale = r.ok();
    out.at.extras = r.at();
    if (x.flags & (actor ? kFosActorExtras : kFosObjectExtras)) readFosExtras(r, x.version, out.extra);
    out.at.items = r.at();
    if (x.has(5) || x.has(27)) out.hasInventory = readFosItems(r, x.version, out.items);
    out.at.tail = r.at();
    out.at.whole = r.ok();
}

// Lo que cambia de un personaje va detrás de sus datos de IA, que son larguísimos y no hacen falta. Se busca por su forma: 49
// bytes de campos de medida fija, tres formID (el del medio, el de su base, casi siempre a cero), el estado, sus listas de
// valores cambiados y los campos con los que empieza cómo se mueve. En una partida de verdad cuadra en un solo sitio
void readLife(const FosFile& f, const FosForm& x, uint32_t base, size_t from, FosRef& out) {
    static constexpr int kBars[] = {48, 43, 38, 36, 34, 29, 27, 22, 20, 15, 10, 5, 1};
    static constexpr size_t kMover[] = {2, 2, 1, 4, 1, 4, 1, 1, 12, 12, 4, 1, 1, 1, 1, 1, 4, 4, 4};
    const uint8_t* d = x.data;
    for (size_t p = std::max<size_t>(from, 49); p + 60 < x.size; ++p) {
        if (d[p + 3] != '|' || d[p + 7] != '|' || d[p - 49] > 1) continue;
        if (!std::all_of(std::begin(kBars), std::end(kBars), [&](int b) { return d[p - size_t(b)] == '|'; })) continue;
        if (const uint32_t raw = uint32_t(d[p]) << 16 | uint32_t(d[p + 1]) << 8 | d[p + 2]; raw && base && f.form(raw) != base) continue;
        FosReader r(f, x);
        r.seek(p + 8);
        const size_t lifeAt = r.at();
        const int life = x.has(10) ? r.get<uint8_t>() : -1;
        if (life > 6) continue;
        for (const auto& [bit, size] : {std::pair<int, size_t>{19, 9}, {23, 7}, {22, 7}})
            if (x.has(bit)) r.skip(r.count() * size);
        for (size_t n : kMover) r.skip(n), r.bar();
        if (!r.ok()) continue;
        out.life = life;
        out.teammate = d[p - 49];
        out.lifeAt = lifeAt, out.mateAt = p - 49;
        return;
    }
}

}  // namespace

FosRef readFosRef(const FosFile& f, const FosForm& x, uint32_t base) {
    FosRef out;
    FosReader r(f, x);
    readPlace(r, x, out);
    const bool actor = x.type != FosForm::kRefr;
    size_t body = 0;
    if (r.ok()) {
        out.at.process = r.at();
        if (actor) r.get<int8_t>();
        body = r.at();
        readBody(r, x, out);
    } else {
        out.extra.whole = false;
    }
    if (actor) readLife(f, x, out.base ? out.base : base, body, out);
    return out;
}

// ------------------------------------------------------------------ misiones

bool readFosQuest(const FosFile& f, const FosForm& x, FosQuest& out) {
    FosReader r(f, x);
    if (x.has(0)) r.get<uint32_t>();
    out.flagsAt = r.at();
    if (x.has(1)) out.flags = r.get<uint8_t>();
    if (x.has(2)) out.delay = r.get<float>();
    // En este orden: las etapas, las variables y los objetivos (al revés que los números de sus marcas)
    out.stagesAt = r.at();
    if (x.has(31)) {
        for (uint32_t k = r.count(); k && r.ok(); --k) {
            const uint8_t stage = r.get<uint8_t>(), done = r.get<uint8_t>();
            for (uint32_t e = r.count(); e && r.ok(); --e) {
                r.get<uint8_t>();
                if (r.get<uint8_t>()) r.raw<uint16_t>(), r.get<uint16_t>();
            }
            if (r.ok() && (done & 1)) out.stages.push_back(stage);
        }
        out.hasStages = r.ok();
    }
    out.varsAt = r.at();
    if (x.has(30)) readFosVars(r, x.version, out.vars), out.hasVars = r.ok();
    out.goalsAt = r.at();
    if (x.has(29))
        for (uint32_t k = r.count(); k && r.ok(); --k) {
            const uint32_t id = r.get<uint32_t>(), v = r.get<uint32_t>();
            if (r.ok()) out.objectives.push_back({id, v});
        }
    out.end = r.at();
    return r.ok();
}

// ------------------------------------------------------------------ el jugador

namespace {

bool readBase(const FosFile& f, const FosForm& x, bool flags, FosPlayer& out) {
    FosReader r(f, x);
    if (flags) r.get<uint32_t>();
    if (x.has(1)) {
        out.female = r.raw<uint32_t>() & 1;
        r.skip(4);
        out.level = r.raw<int16_t>();
        r.skip(6);
        out.karma = r.raw<float>();
        r.skip(4);
        r.bar();
    }
    if (x.has(4))
        for (int list = 0; list < 2; ++list)
            for (uint32_t k = r.count(); k && r.ok(); --k) r.ref();
    if (x.has(2)) {
        for (uint8_t& v : out.special) v = r.raw<uint8_t>();
        r.bar();
        out.hasSpecial = r.ok();
    }
    if (x.has(3)) r.skip(20), r.bar();
    if (x.has(5)) out.name = r.text();
    if (x.has(9)) {
        for (uint8_t& v : out.skills) v = r.raw<uint8_t>();
        for (uint8_t& v : out.offsets) v = r.raw<uint8_t>();
        r.bar();
        out.hasSkills = r.ok();
    }
    if (x.has(10)) out.cls = r.ref();
    if (x.has(25)) out.race = r.ref(), r.ref(), out.hasRace = r.ok() && out.race;
    if (x.has(11)) {
        r.get<uint8_t>();
        for (float& v : out.face) {
            v = r.get<float>();
            if (!plausible(v)) r.fail();
        }
        out.hair = r.ref(), out.eyes = r.ref();
        r.get<float>();
        out.hairColor = r.get<uint32_t>();
        for (uint32_t k = r.count(); k && r.ok(); --k) out.headParts.push_back(r.ref());
        out.hasFace = r.ok();
    }
    if (x.has(24)) out.female = r.get<uint8_t>() & 1;
    out.hasBase = r.ok() && !r.left();
    return out.hasBase;
}

// Una lista de referencias del tipo pedido (0: cualquiera) con lo que lleve detrás cada una
template <class Fn>
int typedList(FosReader& r, const FosTypeOf& type, uint32_t want, Fn&& each) {
    const uint32_t n = r.count();
    for (uint32_t i = 0; i < n && r.ok(); ++i) {
        const uint32_t id = r.ref();
        if (r.ok() && want && id && type(id) != want) r.fail();
        each(id);
    }
    return r.ok() ? int(n) : 0;
}

bool isItem(uint32_t t) {
    for (uint32_t k : {fourcc("WEAP"), fourcc("ARMO"), fourcc("ALCH"), fourcc("AMMO"), fourcc("MISC"), fourcc("KEYM"), fourcc("BOOK"), fourcc("NOTE"), fourcc("INGR"), fourcc("CLOT"), fourcc("LIGH"), fourcc("ARMA")})
        if (t == k) return true;
    return false;
}

// La cola del registro del jugador: temas, notas, objetos, ventajas, diario y objetivos. Devuelve cuánto trae. (Lo que xEdit
// pone entre las ventajas y el diario, cartas y demás, es de New Vegas: aquí no está)
int readLists(FosReader& r, int version, const FosTypeOf& type, FosPlayer& out) {
    int total = typedList(r, type, fourcc("DIAL"), [](uint32_t) {});
    out.notesAt = r.at();
    total += typedList(r, type, fourcc("NOTE"), [&](uint32_t id) { if (id) out.notes.push_back(id); });
    std::vector<FosItem> other;
    if (r.ok()) readFosItems(r, version, other);
    typedList(r, type, 0, [&](uint32_t) { r.get<uint8_t>(), r.get<uint8_t>(); });
    out.perksAt = r.at();
    total += typedList(r, type, fourcc("PERK"), [&](uint32_t id) {
        const int rank = r.get<uint8_t>();
        if (r.ok() && id) out.perks.push_back({id, std::max(rank, 1)});
    });
    if (!r.ok()) return 0;
    const int upToPerks = total;
    for (uint32_t k = r.count(); k && r.ok(); --k) r.get<uint32_t>(), r.get<float>(), r.ref();
    out.logAt = r.at();
    total += typedList(r, type, fourcc("QUST"), [&](uint32_t) { r.get<uint8_t>(), r.get<uint8_t>(); });
    out.goalsAt = r.at();
    total += typedList(r, type, fourcc("QUST"), [&](uint32_t) { r.get<uint32_t>(); });
    out.hasLog = r.ok();
    return r.ok() ? total : upToPerks;  // lo de detrás solo confirma que es aquí
}

void readActor(const FosFile& f, const FosForm& x, const FosTypeOf& type, FosPlayer& out) {
    FosReader r(f, x);
    FosRef ref;
    readPlace(r, x, ref);
    out.valuesAt = r.at();
    for (auto* list : {out.temp, out.perm, out.damage})
        for (int i = 0; i < FosPlayer::kValues; ++i) {
            list[i] = r.get<float>();
            if (!plausible(list[i])) r.fail();
        }
    out.healthDamage = r.get<float>();
    if (!plausible(out.healthDamage)) r.fail();
    out.hasValues = r.ok();
    if (!out.hasValues) r.seek(0);
    size_t from = r.at();
    if (out.hasValues) {
        ref.at.process = r.at();
        r.get<int8_t>();
        readBody(r, x, ref);
        out.extra = ref.extra, out.at = ref.at;
        if (ref.hasScale) out.scale = ref.scale;
        if (ref.hasInventory) out.items = std::move(ref.items), out.hasItems = true, from = r.at();
    }
    // Si algo de delante no se sabe leer, el inventario es la lista más larga en la que todo son objetos
    if (!out.hasItems && (x.has(5) || x.has(27))) {
        for (size_t p = from; p + 8 < x.size; ++p) {
            if (x.data[p + ((x.data[p] & 3) == 0 ? 1 : (x.data[p] & 3) == 1 ? 2 : 4)] != '|') continue;
            r.seek(p);
            std::vector<FosItem> some;
            if (!readFosItems(r, x.version, some) || some.size() <= out.items.size()) continue;
            if (!std::all_of(some.begin(), some.end(), [&](const FosItem& i) { return !i.form || isItem(type(i.form)) || i.form >> 24 == 0xFF; })) continue;
            out.items = std::move(some), out.hasItems = true;
            p = r.at() - 1;
        }
    }
    // Lo demás va detrás de sus datos de IA: donde todas las listas, una tras otra, sean de lo que tienen que ser
    int best = 0;
    for (size_t p = from; p + 40 < x.size; ++p) {
        r.seek(p);
        FosPlayer now;
        const int n = readLists(r, x.version, type, now);
        if (n <= best) continue;
        best = n;
        out.notes = std::move(now.notes), out.perks = std::move(now.perks), out.hasLists = true;
        out.notesAt = now.notesAt, out.perksAt = now.perksAt, out.logAt = now.logAt, out.goalsAt = now.goalsAt, out.hasLog = now.hasLog;
    }
}

}  // namespace

bool readFosPlayer(const FosFile& f, const FosTypeOf& type, FosPlayer& out) {
    for (const FosForm& x : f.forms) {
        if (x.id == kPlayerBase && x.type == FosForm::kNpc) {
            FosPlayer got = out;
            if (readBase(f, x, false, got) || (got = out, readBase(f, x, x.has(0), got))) out = std::move(got);
        } else if (x.id == kPlayerRef && x.type == FosForm::kAchr) {
            readActor(f, x, type, out);
        }
    }
    for (const FosForm& x : f.forms) {
        if (x.type != FosForm::kClas || !x.has(1) || (out.cls && x.id != out.cls) || (!out.cls && x.id != 0x57E6A)) continue;
        FosReader r(f, x);
        if (x.has(0) && x.size >= 25) r.get<uint32_t>();
        for (int i = 0; i < 4; ++i) {
            const int v = r.get<int32_t>();
            if (r.ok() && v >= 32 && v < 32 + FosPlayer::kSkills) out.tags.push_back(v);
        }
    }
    return out.hasValues && out.hasItems;
}

}  // namespace f3
