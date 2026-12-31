#include "soundscape.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <thread>

namespace f3::audio {
namespace {

uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }
int16_t rd16s(const uint8_t* p) { return int16_t(p[0] | (p[1] << 8)); }
float rdf(const uint8_t* p) {
    float f;
    std::memcpy(&f, p, 4);
    return f;
}

std::string zstr(const SubRecord& s) {
    std::string out(reinterpret_cast<const char*>(s.data), s.size);
    out.resize(std::strlen(out.c_str()));
    return out;
}

bool hasExtension(const std::string& p) {
    size_t slash = p.find_last_of('\\');
    size_t dot = p.find_last_of('.');
    return dot != std::string::npos && (slash == std::string::npos || dot > slash);
}

bool isSoundFile(const std::string& name) {
    size_t dot = name.find_last_of('.');
    if (dot == std::string::npos) return false;
    std::string e = name.substr(dot);
    return e == ".wav" || e == ".ogg" || e == ".mp3";
}

// Ruta de un fichero de sonido tal como la guarda el ESM -> ruta dentro de los BSA ("sound\...")
std::string soundPath(const std::string& fnam, bool& isDir) {
    std::string p = BsaArchive::normalize(fnam);
    if (p.rfind("data\\", 0) == 0) p.erase(0, 5);
    if (p.rfind("sound\\", 0) != 0) p = "sound\\" + p;
    while (!p.empty() && p.back() == '\\') p.pop_back();
    isDir = !hasExtension(p);
    return p;
}

// Ruta de la música (MUSC) relativa a Data, sin barra final
std::string musicPathOf(const std::string& fnam) {
    std::string p = BsaArchive::normalize(fnam);
    if (p.rfind("data\\", 0) == 0) p.erase(0, 5);
    while (!p.empty() && p.back() == '\\') p.pop_back();
    if (!p.empty() && p.rfind("music\\", 0) != 0 && p.find('\\') == std::string::npos) p = "music\\" + p;
    return p;
}

uint32_t firstFormId(const EsmFile& esm, const Record& r, uint32_t sub) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm.subRecords(r, subs, scratch)) return 0;
    for (const SubRecord& s : subs)
        if (s.type == sub && s.size >= 4 && rd32(s.data)) return rd32(s.data);
    return 0;
}

float randomIn(std::mt19937& rng, float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); }

}  // namespace

// ---------------------------------------------------------------- ficheros
void SoundFiles::addArchive(std::unique_ptr<BsaArchive> a) {
    if (!a) return;
    std::lock_guard<std::mutex> lk(mu_);
    archives_.push_back(std::move(a));
    dirIndex_.clear();
}

bool SoundFiles::readArchived(const std::string& path, std::vector<uint8_t>& out) const {
    std::lock_guard<std::mutex> lk(mu_);
    for (auto it = archives_.rbegin(); it != archives_.rend(); ++it)
        if (const auto* e = (*it)->find(path)) return (*it)->read(*e, out);
    return false;
}

bool SoundFiles::hasArchived(const std::string& path) const {
    std::lock_guard<std::mutex> lk(mu_);
    for (const auto& a : archives_)
        if (a->find(path)) return true;
    return false;
}

std::vector<std::string> SoundFiles::listArchived(const std::string& dir) const {
    std::lock_guard<std::mutex> lk(mu_);
    if (dirIndex_.empty()) {
        for (const auto& a : archives_)
            for (const auto& e : a->entries()) {
                if (!isSoundFile(e.path)) continue;
                size_t slash = e.path.find_last_of('\\');
                dirIndex_[slash == std::string::npos ? "" : e.path.substr(0, slash)].push_back(e.path);
            }
        for (auto& [k, v] : dirIndex_) std::sort(v.begin(), v.end());
        if (dirIndex_.empty()) dirIndex_[""];  // marca de "ya indexado"
    }
    auto it = dirIndex_.find(BsaArchive::normalize(dir));
    return it == dirIndex_.end() ? std::vector<std::string>{} : it->second;
}

// ---------------------------------------------------------------- SOUN
bool readSoundDef(const EsmFile& esm, uint32_t formId, SoundDef& out) {
    const Record* r = esm.byFormId(formId);
    if (!r || r->type != fourcc("SOUN")) return false;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm.subRecords(*r, subs, scratch)) return false;
    out = SoundDef{};
    out.id = formId;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("EDID")) out.editorId = zstr(s);
        else if (s.type == fourcc("FNAM")) out.file = soundPath(zstr(s), out.isDir);
        else if ((s.type == fourcc("SNDD") || s.type == fourcc("SNDX")) && s.size >= 12) {
            // SNDD (36 bytes): distancia mínima (×5), máxima (×100), ajuste de frecuencia (%), relleno,
            // indicadores, atenuación fija (centésimas de dB), horas de fin e inicio, 5 puntos de la curva...
            if (s.data[0]) out.minDist = s.data[0] * 5.0f;
            if (s.data[1]) out.maxDist = s.data[1] * 100.0f;
            out.pitch = 1.0f + int8_t(s.data[2]) / 100.0f;
            out.flags = rd32(s.data + 4);
            out.gain = std::pow(10.0f, -std::abs(float(rd16s(s.data + 8))) / 2000.0f);
            // Horas: byte 10 el fin, byte 11 el inicio (los grillos, de 214 a 80: de 20:00 a 7:30)
            out.stopHour = s.data[10] * 24.0f / 256.0f;
            out.startHour = s.data[11] * 24.0f / 256.0f;
            if (s.size >= 22) {
                int16_t pts[5];
                bool sane = true;
                for (int i = 0; i < 5; ++i) {
                    pts[i] = rd16s(s.data + 12 + i * 2);
                    sane &= pts[i] >= 0 && pts[i] <= 100;
                }
                if (sane && pts[0] > 0) {
                    out.hasCurve = true;
                    for (int i = 0; i < 5; ++i) out.curve[i] = pts[i] / 100.0f;
                }
            }
        }
    }
    if (out.maxDist <= out.minDist) out.maxDist = out.minDist * 4;
    return !out.file.empty();
}

VoiceParams voiceParams(const SoundDef& d, std::mt19937& rng) {
    VoiceParams p;
    p.gain = d.gain;
    p.pitch = d.pitch;
    if (d.flags & SoundDef::kRandomFreq) p.pitch *= randomIn(rng, 0.94f, 1.06f);
    p.loop = d.loop();
    p.positional = !d.is2D();
    p.minDist = d.minDist;
    p.maxDist = d.maxDist;
    p.hasCurve = d.hasCurve;
    std::memcpy(p.curve, d.curve, sizeof(p.curve));
    return p;
}

// ---------------------------------------------------------------- caché
std::shared_ptr<const Pcm> PcmCache::get(const SoundFiles& files, const std::string& path, std::string* error) {
    std::string key = BsaArchive::normalize(path);
    {
        std::lock_guard<std::mutex> lk(mu_);
        auto it = map_.find(key);
        if (it != map_.end()) return it->second;
    }
    std::vector<uint8_t> bytes;
    if (!files.readArchived(key, bytes)) {
        if (error) *error = "no está en los BSA: " + key;
        return nullptr;
    }
    auto pcm = std::make_shared<Pcm>();
    std::string err;
    if (!decode(bytes.data(), bytes.size(), *pcm, &err)) {
        if (error) *error = key + ": " + err;
        return nullptr;
    }
    std::lock_guard<std::mutex> lk(mu_);
    map_[key] = pcm;
    return pcm;
}

void PcmCache::trim(size_t maxBytes) {
    std::lock_guard<std::mutex> lk(mu_);
    size_t total = 0;
    for (auto& [k, v] : map_) total += v->samples.size() * 2;
    for (auto it = map_.begin(); it != map_.end() && total > maxBytes;) {
        if (it->second.use_count() == 1) {
            total -= it->second->samples.size() * 2;
            it = map_.erase(it);
        } else {
            ++it;
        }
    }
}

std::shared_ptr<const Pcm> loadSound(const SoundFiles& files, PcmCache& cache, const SoundDef& d, std::mt19937& rng,
                                     std::string* error) {
    std::string path = d.file;
    if (d.isDir) {
        std::vector<std::string> list = files.listArchived(d.file);
        if (list.empty()) {
            if (error) *error = "carpeta vacía o inexistente: " + d.file;
            return nullptr;
        }
        path = list[std::uniform_int_distribution<size_t>(0, list.size() - 1)(rng)];
    }
    return cache.get(files, path, error);
}

void reverbPreset(int env, float& wet, float& decay) {
    struct P { float decay, wet; };
    static const P kPresets[] = {
        {0, 0},        {1.49f, 0.12f}, {1.49f, 0.12f}, {0.17f, 0.05f}, {0.40f, 0.10f}, {1.49f, 0.25f},
        {0.50f, 0.06f}, {2.31f, 0.20f}, {4.32f, 0.20f}, {3.92f, 0.20f}, {2.91f, 0.30f}, {7.24f, 0.20f},
        {10.05f, 0.20f}, {0.30f, 0.03f}, {1.49f, 0.15f}, {2.70f, 0.20f}, {1.49f, 0.12f}, {1.49f, 0.06f},
        {1.49f, 0.06f}, {1.49f, 0.08f}, {1.49f, 0.12f}, {1.49f, 0.04f}, {1.65f, 0.10f}, {2.81f, 0.30f},
        {1.49f, 0.30f}, {1.10f, 0.12f}, {1.30f, 0.15f}, {1.49f, 0.18f}, {1.80f, 0.18f}, {1.80f, 0.22f},
        {1.30f, 0.15f},
    };
    if (env < 0 || size_t(env) >= sizeof(kPresets) / sizeof(kPresets[0])) env = 0;
    wet = kPresets[env].wet;
    decay = kPresets[env].decay;
}

// ---------------------------------------------------------------- celda
// Común a interiores y exteriores: espacio acústico, música, regiones (exterior) y referencias de la celda
static void gatherFromCell(const EsmFile& esm, const SoundFiles& files, PcmCache& cache, const Record* cell,
                           CellSounds& out, std::mt19937& rng, const std::vector<const Record*>* extraRefs = nullptr) {
    out.found = true;
    out.cellFormId = cell->formId;

    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    uint32_t aspc = 0, musc = 0;
    std::vector<uint32_t> regions;
    if (esm.subRecords(*cell, subs, scratch))
        for (const SubRecord& s : subs) {
            if (s.type == fourcc("XCAS") && s.size >= 4) aspc = rd32(s.data);
            else if (s.type == fourcc("XCMO") && s.size >= 4) musc = rd32(s.data);
            else if (s.type == fourcc("XCLR"))
                for (uint32_t i = 0; i + 4 <= s.size; i += 4) regions.push_back(rd32(s.data + i));
        }

    auto note = [&](const std::string& what) {
        if (out.problems.size() < 50) out.problems.push_back(what);
    };

    // Espacio acústico: el primer SNAM es el bucle de ambiente; ANAM, el tipo de acústica (reverberación)
    if (aspc) {
        if (const Record* a = esm.byFormId(aspc)) {
            std::vector<SubRecord> as;
            std::vector<uint8_t> asc;
            if (esm.subRecords(*a, as, asc))
                for (const SubRecord& s : as)
                    if (s.type == fourcc("ANAM") && s.size >= 4) out.environment = int(rd32(s.data));
            uint32_t snd = firstFormId(esm, *a, fourcc("SNAM"));
            if (snd && readSoundDef(esm, snd, out.ambientDef)) {
                std::string err;
                out.ambient = loadSound(files, cache, out.ambientDef, rng, &err);
                if (!out.ambient) note(err);
            }
        }
    }
    // Música
    auto useMusic = [&](uint32_t id) {
        const Record* m = id ? esm.byFormId(id) : nullptr;
        if (!m || m->type != fourcc("MUSC")) return;
        out.hasMusicRecord = true;
        std::vector<SubRecord> ms;
        std::vector<uint8_t> msc;
        if (esm.subRecords(*m, ms, msc))
            for (const SubRecord& s : ms) {
                if (s.type == fourcc("FNAM")) out.musicPath = musicPathOf(zstr(s));
                else if (s.type == fourcc("EDID")) out.musicEditorId = zstr(s);
            }
    };
    useMusic(musc);

    // Regiones (exterior): los datos van en bloques que empiezan por RDAT (tipo en los 4 primeros bytes). Los de
    // tipo 7 son de sonido: RDMO, la música (si la celda no trae la suya), y RDSD, una lista de sonidos sueltos
    // de 12 bytes (SOUN, indicadores de tiempo atmosférico, probabilidad en millonésimas).
    std::vector<SubRecord> rs;
    std::vector<uint8_t> rsc;
    for (uint32_t rid : regions) {
        const Record* reg = esm.byFormId(rid);
        if (!reg || reg->type != fourcc("REGN") || !esm.subRecords(*reg, rs, rsc)) continue;
        uint32_t kind = 0;
        for (const SubRecord& s : rs) {
            if (s.type == fourcc("RDAT") && s.size >= 4) kind = rd32(s.data);
            if (kind != 7) continue;
            if (s.type == fourcc("RDMO") && s.size >= 4 && !musc && !out.hasMusicRecord) useMusic(rd32(s.data));
            if (s.type != fourcc("RDSD")) continue;
            for (uint32_t i = 0; i + 12 <= s.size; i += 12) {
                uint32_t snd = rd32(s.data + i);
                uint32_t chance = rd32(s.data + i + 8);
                CellSounds::Emitter e;
                e.weatherFlags = rd32(s.data + i + 4) & 0x0F;
                e.refId = rid;
                e.source = "REGN";
                e.around = true;
                e.chance = std::min(1.0f, std::max(0.05f, float(chance) / 1e6f));
                if (!readSoundDef(esm, snd, e.def)) continue;
                std::string err;
                e.pcm = loadSound(files, cache, e.def, rng, &err);
                if (!e.pcm) {
                    if (out.problems.size() < 50) out.problems.push_back(err);
                    continue;
                }
                out.emitters.push_back(std::move(e));
            }
        }
    }

    // Referencias de la celda
    std::map<uint32_t, SoundDef> defs;
    auto def = [&](uint32_t id) -> const SoundDef* {
        auto it = defs.find(id);
        if (it == defs.end()) {
            SoundDef d;
            if (!readSoundDef(esm, id, d)) d.id = 0;
            it = defs.emplace(id, d).first;
        }
        return it->second.id ? &it->second : nullptr;
    };
    std::vector<const Record*> refs = esm.cellChildren(*cell);
    if (extraRefs) refs.insert(refs.end(), extraRefs->begin(), extraRefs->end());
    for (const Record* ref : refs) {
        if (ref->type != fourcc("REFR")) continue;
        uint32_t base = 0;
        float pos[3] = {0, 0, 0};
        bool disabled = (ref->flags & 0x800) != 0;  // referencia desactivada de inicio
        if (!esm.subRecords(*ref, subs, scratch)) continue;
        for (const SubRecord& s : subs) {
            if (s.type == fourcc("NAME") && s.size >= 4) base = rd32(s.data);
            else if (s.type == fourcc("DATA") && s.size >= 12)
                for (int i = 0; i < 3; ++i) pos[i] = rdf(s.data + i * 4);
        }
        const Record* b = base ? esm.byFormId(base) : nullptr;
        if (!b || disabled) continue;
        uint32_t snd = 0;
        const char* source = nullptr;
        if (b->type == fourcc("SOUN")) {
            snd = base;
            source = "SOUN";
        } else if (b->type == fourcc("ACTI") || b->type == fourcc("LIGH") || b->type == fourcc("MSTT")) {
            snd = firstFormId(esm, *b, fourcc("SNAM"));
            source = b->type == fourcc("ACTI") ? "ACTI" : b->type == fourcc("LIGH") ? "LIGH" : "MSTT";
        } else if (b->type == fourcc("DOOR")) {
            if (out.doors.count(base)) continue;
            CellSounds::DoorSounds ds;
            uint32_t o = firstFormId(esm, *b, fourcc("SNAM")), c = firstFormId(esm, *b, fourcc("ANAM"));
            std::string err;
            if (o && def(o)) {
                ds.open = *def(o);
                if (!(ds.openPcm = loadSound(files, cache, ds.open, rng, &err))) note(err);
            }
            if (c && def(c)) {
                ds.close = *def(c);
                if (!(ds.closePcm = loadSound(files, cache, ds.close, rng, &err))) note(err);
            }
            if (ds.openPcm || ds.closePcm) out.doors[base] = std::move(ds);
            continue;
        }
        if (!snd) continue;
        const SoundDef* d = def(snd);
        if (!d) continue;
        CellSounds::Emitter e;
        e.refId = ref->formId;
        std::memcpy(e.pos, pos, sizeof(pos));
        e.def = *d;
        e.source = source;
        std::string err;
        e.pcm = loadSound(files, cache, e.def, rng, &err);
        if (!e.pcm) {
            note(err);
            continue;
        }
        out.emitters.push_back(std::move(e));
    }
}

bool gatherCellSounds(const EsmFile& esm, const SoundFiles& files, PcmCache& cache, const std::string& cellEditorId,
                      CellSounds& out, uint32_t seed) {
    out = CellSounds{};
    out.cell = cellEditorId;
    std::mt19937 rng(seed);
    const Record* cell = esm.byEditorId(cellEditorId);
    if (!cell || cell->type != fourcc("CELL")) return false;
    gatherFromCell(esm, files, cache, cell, out, rng);
    return true;
}

// Referencias persistentes de un espacio de mundo (las de su celda persistente, que no tiene coordenadas), por la
// celda en la que caen según su posición. Se calcula una vez por mundo y se guarda.
static const std::vector<const Record*>* persistentRefsAt(const EsmFile& esm, uint32_t worldId, int x, int y) {
    using Map = std::map<std::pair<int, int>, std::vector<const Record*>>;
    static std::mutex mu;
    static std::map<std::pair<const EsmFile*, uint32_t>, Map> cache;
    std::lock_guard<std::mutex> lk(mu);
    auto key = std::make_pair(&esm, worldId);
    auto it = cache.find(key);
    if (it == cache.end()) {
        Map m;
        const auto& groups = esm.groups();
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        for (const Record& c : esm.records()) {
            // La celda persistente cuelga directamente del GRUP del mundo
            if (c.type != fourcc("CELL") || c.parentGroup < 0) continue;
            const Group& g = groups[size_t(c.parentGroup)];
            if (g.type != kGroupWorldChildren || g.label != worldId) continue;
            for (const Record* r : esm.cellChildren(c)) {
                if (r->type != fourcc("REFR") || !esm.subRecords(*r, subs, scratch)) continue;
                for (const SubRecord& s : subs)
                    if (s.type == fourcc("DATA") && s.size >= 12) {
                        int cx = int(std::floor(rdf(s.data) / 4096.0f)), cy = int(std::floor(rdf(s.data + 4) / 4096.0f));
                        m[{cx, cy}].push_back(r);
                        break;
                    }
            }
        }
        // Sin límite de tamaño: un mundo por partida, y son solo punteros
        it = cache.emplace(key, std::move(m)).first;
    }
    auto c = it->second.find({x, y});
    return c == it->second.end() ? nullptr : &c->second;
}

bool gatherExteriorSounds(const EsmFile& esm, const SoundFiles& files, PcmCache& cache, uint32_t cellFormId,
                          CellSounds& out, uint32_t seed) {
    out = CellSounds{};
    out.exterior = true;
    std::mt19937 rng(seed);
    const Record* cell = esm.byFormId(cellFormId);
    if (!cell || cell->type != fourcc("CELL")) return false;
    out.cell = esm.editorId(*cell);
    // Coordenadas de la celda (XCLC) para añadir las referencias persistentes del mundo que caen en ella: muchas
    // fuentes de sonido (hogueras, radios, máquinas) son persistentes y no cuelgan de la celda.
    const std::vector<const Record*>* extra = nullptr;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (uint32_t world = esm.worldOf(*cell); world && esm.subRecords(*cell, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc("XCLC") && s.size >= 8) {
                int32_t x, y;
                std::memcpy(&x, s.data, 4);
                std::memcpy(&y, s.data + 4, 4);
                extra = persistentRefsAt(esm, world, x, y);
                break;
            }
    gatherFromCell(esm, files, cache, cell, out, rng, extra);
    return true;
}

// ---------------------------------------------------------------- mundo
SoundWorld::SoundWorld(Mixer& mixer, SoundFiles& files)
    : mixer_(mixer), files_(files), cache_(std::make_shared<PcmCache>()), inbox_(std::make_shared<Inbox>()) {}

SoundWorld::SoundWorld(Mixer& mixer, std::shared_ptr<SoundFiles> files)
    : SoundWorld(mixer, *files) {
    inbox_->keepFiles = std::move(files);
}

SoundWorld::~SoundWorld() {
    std::lock_guard<std::mutex> lk(inbox_->mu);
    ++inbox_->generation;  // que los hilos que sigan vivos no entreguen nada
}

void SoundWorld::gatherAsync(std::shared_ptr<const EsmFile> esm,
                             std::function<void(const EsmFile&, const SoundFiles&, PcmCache&, CellSounds&, uint32_t)> fn) {
    esm_ = esm;
    uint32_t gen;
    {
        std::lock_guard<std::mutex> lk(inbox_->mu);
        gen = ++inbox_->generation;
        inbox_->cell.reset();
    }
    std::shared_ptr<Inbox> inbox = inbox_;
    std::shared_ptr<PcmCache> cache = cache_;
    const SoundFiles* files = &files_;
    uint32_t seed = rng_();
    std::thread([esm, files, cache, inbox, gen, seed, fn = std::move(fn)]() {
        auto cs = std::make_unique<CellSounds>();
        fn(*esm, *files, *cache, *cs, seed);
        cache->trim(48u << 20);
        std::lock_guard<std::mutex> lk(inbox->mu);
        if (inbox->generation == gen) inbox->cell = std::move(cs);
    }).detach();
}

void SoundWorld::enterCell(std::shared_ptr<const EsmFile> esm, const std::string& cellEditorId) {
    exteriorCell_ = 0;
    gatherAsync(std::move(esm), [cellEditorId](const EsmFile& e, const SoundFiles& f, PcmCache& c, CellSounds& out,
                                               uint32_t seed) { gatherCellSounds(e, f, c, cellEditorId, out, seed); });
}

void SoundWorld::enterExteriorCell(std::shared_ptr<const EsmFile> esm, uint32_t cellFormId) {
    if (!cellFormId || cellFormId == exteriorCell_) return;
    exteriorCell_ = cellFormId;
    gatherAsync(std::move(esm), [cellFormId](const EsmFile& e, const SoundFiles& f, PcmCache& c, CellSounds& out,
                                             uint32_t seed) { gatherExteriorSounds(e, f, c, cellFormId, out, seed); });
}

void SoundWorld::leaveCell() {
    exteriorCell_ = 0;
    {
        std::lock_guard<std::mutex> lk(inbox_->mu);
        ++inbox_->generation;
        inbox_->cell.reset();
    }
    stopLoops(0.4f);  // los sueltos (la puerta que se acaba de abrir) terminan solos
    cur_.reset();
    setWeatherLoop(0);  // dentro no hay tiempo atmosférico
    skyHour_ = -1;
    skyClass_ = 0;
}

void SoundWorld::stopLoops(float fade) {
    if (ambientVoice_) mixer_.stop(ambientVoice_, fade);
    for (const Running& r : running_)
        if (r.voice) mixer_.stop(r.voice, fade);
    ambientVoice_ = 0;
    running_.clear();
}

void SoundWorld::startCell() {
    // De una celda exterior a otra: el ambiente sigue si es el mismo, y los sueltos que suenan terminan solos
    // (si no, cada vez que se cruza el borde de una celda se cortarían los grillos).
    bool keepAmbient = cur_->ambient && cur_->ambient == ambientPcm_ && ambientVoice_ && mixer_.playing(ambientVoice_);
    if (cur_->exterior) {
        if (ambientVoice_ && !keepAmbient) mixer_.stop(ambientVoice_, 1.0f);
        for (const Running& r : running_)
            if (r.voice && r.loop) mixer_.stop(r.voice, 0.5f);
        running_.clear();
        if (!keepAmbient) ambientVoice_ = 0;
    } else {
        stopLoops(0.5f);
        keepAmbient = false;
    }
    ambientPcm_ = cur_->ambient;
    {
        float wet, decay;
        reverbPreset(cur_->environment, wet, decay);
        mixer_.setReverb(wet, decay);
    }
    if (cur_->ambient && !keepAmbient) {
        VoiceParams p = voiceParams(cur_->ambientDef, rng_);
        p.positional = false;  // el ambiente del espacio acústico envuelve
        p.loop = true;
        p.gain *= ambientGain;
        ambientVoice_ = mixer_.play(cur_->ambient, p);
    }
    for (size_t i = 0; i < cur_->emitters.size(); ++i) {
        const CellSounds::Emitter& e = cur_->emitters[i];
        Running r{i, 0, 0, e.def.loop()};
        if (e.def.loop() && !e.around) {
            VoiceParams p = voiceParams(e.def, rng_);
            p.gain *= effectsGain;
            std::memcpy(p.pos, e.pos, sizeof(p.pos));
            r.voice = mixer_.play(e.pcm, p);
        } else if (e.around) {
            r.loop = false;  // los de la región siempre sueltos, aunque el SOUN diga bucle
            r.wait = randomIn(rng_, 2.0f, 20.0f) / e.chance;
        } else {
            r.wait = randomIn(rng_, 1.0f, 12.0f);  // sueltos: el primero pronto, luego cada rato
        }
        running_.push_back(r);
    }
    // Música: la de la celda (o su región) o, sin música, la carpeta por defecto de interiores o de exteriores.
    // Si la celda trae un MUSC sin fichero (p. ej. "1NoMusic" en el Refugio 101), es silencio a propósito
    std::string dir = cur_->hasMusicRecord ? cur_->musicPath
                                           : cur_->exterior ? fallbackExteriorMusic : fallbackInteriorMusic;
    if (dir != musicDir_) {
        musicDir_ = dir;
        mixer_.stopMusic(3.0f);
        musicWait_ = 2.0f;
    }
}

void SoundWorld::update(float dt) {
    {
        std::unique_ptr<CellSounds> ready;
        {
            std::lock_guard<std::mutex> lk(inbox_->mu);
            ready = std::move(inbox_->cell);
        }
        if (ready) {
            cur_ = std::move(ready);
            startCell();
        }
    }
    if (cur_) {
        for (Running& r : running_) {
            const CellSounds::Emitter& e = cur_->emitters[r.emitter];
            if (r.loop) continue;
            if (r.voice && mixer_.playing(r.voice)) continue;
            r.voice = 0;
            r.wait -= dt;
            if (r.wait > 0) continue;
            if (!mayPlay(e)) {  // no es su hora o su tiempo: se vuelve a mirar dentro de un rato
                r.wait = randomIn(rng_, 5.0f, 15.0f);
                continue;
            }
            VoiceParams p = voiceParams(e.def, rng_);
            p.gain *= e.around ? regionGain : effectsGain;
            p.loop = false;
            if (e.around) {
                // Región: en un punto al azar alrededor del oyente (5 a 20 m), un poco por encima del suelo
                float l[3];
                mixer_.listenerPosition(l);
                float a = randomIn(rng_, 0.0f, 6.2831853f), d = randomIn(rng_, 350.0f, 1400.0f);
                p.pos[0] = l[0] + std::cos(a) * d;
                p.pos[1] = l[1] + std::sin(a) * d;
                p.pos[2] = l[2] + randomIn(rng_, -60.0f, 60.0f);
            } else {
                std::memcpy(p.pos, e.pos, sizeof(p.pos));
            }
            std::shared_ptr<const Pcm> pcm = e.pcm;
            if (e.def.isDir) {  // carpeta: otra variante cada vez
                std::shared_ptr<const Pcm> other = loadSound(files_, *cache_, e.def, rng_);
                if (other) pcm = other;
            }
            r.voice = mixer_.play(pcm, p);
            r.wait = e.around ? randomIn(rng_, 8.0f, 30.0f) / e.chance : randomIn(rng_, 6.0f, 25.0f);
        }
    }
    updateMusic(dt);
    mixer_.pumpMusic();
}

std::string SoundWorld::pickMusicFile(const std::string& path) {
    if (path.empty()) return {};
    if (hasExtension(path)) return path;
    auto it = looseDirs_.find(path);
    if (it == looseDirs_.end()) {
        std::vector<std::string> names;
        if (files_.listLoose) {
            for (std::string n : files_.listLoose(path)) {
                n = BsaArchive::normalize(n);
                if (isSoundFile(n)) names.push_back(path + "\\" + n);
            }
        }
        for (const std::string& n : files_.listArchived(path)) names.push_back(n);
        std::sort(names.begin(), names.end());
        it = looseDirs_.emplace(path, std::move(names)).first;
    }
    const auto& list = it->second;
    if (list.empty()) return {};
    size_t i = std::uniform_int_distribution<size_t>(0, list.size() - 1)(rng_);
    if (list.size() > 1 && list[i] == lastTrack_) i = (i + 1) % list.size();  // no repetir la última
    return list[i];
}

void SoundWorld::updateMusic(float dt) {
    // ¿Ha llegado una pista que se estaba leyendo?
    if (musicLoading_) {
        std::unique_ptr<Stream> s;
        bool done;
        {
            std::lock_guard<std::mutex> lk(inbox_->mu);
            done = inbox_->musicDone;
            s = std::move(inbox_->music);
            if (done) inbox_->musicDone = false;
        }
        if (!done) return;
        musicLoading_ = false;
        if (s) mixer_.playMusic(std::move(s), musicGain, 2.0f);
        else musicWait_ = 30.0f;  // no se pudo: se reintenta más tarde
        return;
    }
    if (musicDir_.empty() || mixer_.musicPlaying()) return;
    musicWait_ -= dt;
    if (musicWait_ > 0) return;
    musicWait_ = randomIn(rng_, 8.0f, 20.0f);  // silencio entre pistas, como en el juego

    std::string file = pickMusicFile(musicDir_);
    if (file.empty()) {
        musicWait_ = 1e9f;  // carpeta vacía: no se insiste hasta cambiar de celda
        return;
    }
    lastTrack_ = file;
    // Primero en los BSA; si no, suelto (en Android, el descriptor se pide aquí, en el hilo principal)
    FILE* f = nullptr;
    if (!files_.hasArchived(file)) {
        if (!files_.openLoose) return;
        f = files_.openLoose(file);
        if (!f) return;
    }
    musicLoading_ = true;
    std::shared_ptr<Inbox> inbox = inbox_;
    const SoundFiles* files = &files_;
    std::thread([f, file, files, inbox]() {
        std::vector<uint8_t> bytes;
        if (f) {
            uint8_t buf[1 << 16];
            size_t n;
            while ((n = fread(buf, 1, sizeof(buf), f)) > 0) bytes.insert(bytes.end(), buf, buf + n);
            fclose(f);
        } else {
            files->readArchived(file, bytes);
        }
        std::unique_ptr<Stream> s = bytes.empty() ? nullptr : openStream(std::move(bytes));
        std::lock_guard<std::mutex> lk(inbox->mu);
        inbox->music = std::move(s);
        inbox->musicDone = true;
    }).detach();
}

void SoundWorld::playDoor(uint32_t doorBaseId, const float pos[3], bool opening) {
    if (!cur_) return;
    auto it = cur_->doors.find(doorBaseId);
    if (it == cur_->doors.end() && esm_) {
        // Puerta que no es de la celda del sonido (en el exterior, las de las celdas vecinas): se lee ahora
        CellSounds::DoorSounds ds;
        const Record* b = esm_->byFormId(doorBaseId);
        if (b && b->type == fourcc("DOOR")) {
            uint32_t o = firstFormId(*esm_, *b, fourcc("SNAM")), c = firstFormId(*esm_, *b, fourcc("ANAM"));
            if (o && readSoundDef(*esm_, o, ds.open)) ds.openPcm = loadSound(files_, *cache_, ds.open, rng_);
            if (c && readSoundDef(*esm_, c, ds.close)) ds.closePcm = loadSound(files_, *cache_, ds.close, rng_);
        }
        it = cur_->doors.emplace(doorBaseId, std::move(ds)).first;  // aunque no tenga sonido: no se vuelve a buscar
    }
    if (it == cur_->doors.end()) return;
    const SoundDef& d = opening ? it->second.open : it->second.close;
    std::shared_ptr<const Pcm> pcm = opening ? it->second.openPcm : it->second.closePcm;
    if (!pcm) {  // sin sonido de cerrar: vale el de abrir
        pcm = it->second.openPcm;
        if (!pcm) return;
    }
    VoiceParams p = voiceParams(pcm == it->second.openPcm ? it->second.open : d, rng_);
    p.gain *= effectsGain;
    p.loop = false;
    std::memcpy(p.pos, pos, sizeof(p.pos));
    mixer_.play(pcm, p);
}

bool SoundWorld::mayPlay(const CellSounds::Emitter& e) const {
    if (!e.def.activeAt(skyHour_)) return false;
    if (e.around && e.weatherFlags && skyClass_ && !(e.weatherFlags & skyClass_)) return false;
    return true;
}

void SoundWorld::setSky(float hour, uint32_t weatherClass) {
    skyHour_ = hour;
    skyClass_ = weatherClass & 0x0F;
}

void SoundWorld::setWeatherLoop(uint32_t sounFormId) {
    if (sounFormId == weatherSound_) return;
    weatherSound_ = sounFormId;
    if (weatherVoice_) mixer_.stop(weatherVoice_, 3.0f);
    weatherVoice_ = 0;
    SoundDef d;
    if (!esm_ || !sounFormId || !readSoundDef(*esm_, sounFormId, d)) return;
    std::shared_ptr<const Pcm> pcm = loadSound(files_, *cache_, d, rng_);
    if (!pcm) return;
    VoiceParams p = voiceParams(d, rng_);
    p.positional = false;
    p.loop = true;
    p.gain *= ambientGain;
    weatherVoice_ = mixer_.play(pcm, p);
}

void SoundWorld::setScriptMusic(const EsmFile& esm, uint32_t muscFormId) {
    const Record* m = esm.byFormId(muscFormId);
    if (!m || m->type != fourcc("MUSC")) return;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    std::string dir;
    if (esm.subRecords(*m, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc("FNAM")) dir = musicPathOf(zstr(s));
    if (dir == musicDir_) return;  // hay guiones que la piden cada fotograma
    musicDir_ = dir;
    mixer_.stopMusic(1.0f);
    musicWait_ = 0.5f;
}

void SoundWorld::playSound(uint32_t sounFormId, const float* pos) {
    if (esm_) playSound(*esm_, sounFormId, pos);
}

void SoundWorld::playSound(const EsmFile& esm, uint32_t sounFormId, const float* pos) {
    SoundDef d;
    if (!readSoundDef(esm, sounFormId, d)) return;
    std::shared_ptr<const Pcm> pcm = loadSound(files_, *cache_, d, rng_);
    if (!pcm) return;
    VoiceParams p = voiceParams(d, rng_);
    p.gain *= effectsGain;
    p.loop = false;
    if (pos) std::memcpy(p.pos, pos, sizeof(p.pos));
    else p.positional = false;
    mixer_.play(pcm, p);
}

int SoundWorld::startLoop(const EsmFile& esm, uint32_t sounFormId, const float pos[3], float& gain) {
    SoundDef d;
    if (!readSoundDef(esm, sounFormId, d)) return 0;
    std::shared_ptr<const Pcm> pcm = loadSound(files_, *cache_, d, rng_);
    if (!pcm) return 0;
    VoiceParams p = voiceParams(d, rng_);
    gain = p.gain * effectsGain;
    p.gain = 0, p.loop = true, p.positional = true;
    std::memcpy(p.pos, pos, sizeof(p.pos));
    return mixer_.play(pcm, p);
}

}  // namespace f3::audio
