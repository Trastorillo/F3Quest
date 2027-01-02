#include "esm.h"
#include "own_records.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <unordered_set>

#include "charset.h"
#include "inflate.h"

namespace f3 {
namespace {

constexpr size_t kHeader = 24;

uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }
uint16_t rd16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }

void setErr(std::string* e, const std::string& msg) {
    if (e) *e = msg;
}

std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

void wr32(std::vector<uint8_t>& o, size_t at, uint32_t v) {
    o[at] = uint8_t(v);
    o[at + 1] = uint8_t(v >> 8);
    o[at + 2] = uint8_t(v >> 16);
    o[at + 3] = uint8_t(v >> 24);
}

std::string baseName(const std::string& path) {
    size_t sl = path.find_last_of("/\\");
    return sl == std::string::npos ? path : path.substr(sl + 1);
}

bool readWhole(FILE* f, std::vector<uint8_t>& out) {
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    out.resize(len > 0 ? size_t(len) : 0);
    bool ok = len > 0 && fread(out.data(), 1, out.size(), f) == out.size();
    fclose(f);
    return ok;
}

// Másters de la cabecera TES4 de un plugin sin cargar
std::vector<std::string> mastersOf(const std::vector<uint8_t>& d) {
    std::vector<std::string> out;
    if (d.size() < kHeader) return out;
    size_t size = rd32(&d[4]), pos = kHeader, end = std::min(d.size(), kHeader + size);
    while (pos + 6 <= end) {
        uint32_t t = rd32(&d[pos]);
        uint16_t n = rd16(&d[pos + 4]);
        pos += 6;
        if (pos + n > end) break;
        if (t == fourcc("MAST")) out.emplace_back(reinterpret_cast<const char*>(&d[pos]), strnlen(reinterpret_cast<const char*>(&d[pos]), n));
        pos += n;
    }
    return out;
}

// Subregistros con datos binarios grandes que no llevan formID (o no alineados): no se renumeran
bool opaqueSub(uint32_t t, uint32_t record) {
    if (t == fourcc("RNAM") && (record == fourcc("NPC_") || record == fourcc("ACTI"))) return false;
    static const uint32_t kOpaque[] = {
        fourcc("MODT"), fourcc("MO2T"), fourcc("MO3T"), fourcc("MO4T"), fourcc("DMDT"), fourcc("VHGT"),
        fourcc("VNML"), fourcc("VCLR"), fourcc("VTXT"), fourcc("NVVX"), fourcc("NVTR"), fourcc("NVCA"),
        fourcc("NVDP"), fourcc("NVGD"), fourcc("NVEX"), fourcc("OFST"), fourcc("SCDA"), fourcc("SCTX"),
        fourcc("FGGS"), fourcc("FGGA"), fourcc("FGTS"), fourcc("EDID"), fourcc("FULL"), fourcc("DESC"),
        fourcc("NAM1"), fourcc("MODL"), fourcc("ICON"), fourcc("MICO"), fourcc("ITXT"), fourcc("RNAM"),
        fourcc("XPWR"), fourcc("NVMI"), fourcc("NVCI"),
    };
    for (uint32_t o : kOpaque)
        if (o == t) return true;
    return false;
}

// Pasa los formID de un plugin al orden de carga (ver esm.h)
struct Remap {
    uint8_t map[256];
    size_t localCount = 0;  // índices locales con sentido: másters + el propio
    uint8_t own = 0;        // índice local del propio plugin
    std::unordered_set<uint32_t> ownLow;
    const std::function<bool(uint32_t)>* exists = nullptr;  // registro de un máster ya cargado
    size_t words = 0;

    bool identity() const {
        for (size_t i = 0; i < localCount; ++i)
            if (map[i] != i) return false;
        return true;
    }
    uint32_t id(uint32_t v) const {
        uint32_t t = v >> 24;
        if (t >= localCount || map[t] == t) return v;
        return (uint32_t(map[t]) << 24) | (v & 0xFFFFFF);
    }
    // Una palabra de datos: solo si parece un formID de verdad
    uint32_t word(uint32_t v) {
        uint32_t t = v >> 24;
        if (t >= localCount || map[t] == t) return v;
        uint32_t low = v & 0xFFFFFF;
        if (t == own ? !ownLow.count(low) : !(*exists)((uint32_t(map[t]) << 24) | low)) return v;
        ++words;
        return (uint32_t(map[t]) << 24) | low;
    }
};

bool groupLabelIsForm(int32_t type) {
    return type == kGroupWorldChildren || type == kGroupCellChildren || type == kGroupTopicChildren ||
           type == kGroupCellPersistent || type == kGroupCellTemporary || type == kGroupCellVisibleDistant;
}

// Copia [pos, end) a out descomprimiendo los registros y renumerando sus formID
bool rewrite(const std::vector<uint8_t>& in, size_t pos, size_t end, std::vector<uint8_t>& out, Remap& m,
             std::string* error) {
    std::vector<uint8_t> scratch;
    while (pos < end) {
        if (pos + kHeader > end) { setErr(error, "cabecera truncada"); return false; }
        const uint8_t* h = &in[pos];
        uint32_t type = rd32(h), size = rd32(h + 4);
        size_t at = out.size();
        out.insert(out.end(), h, h + kHeader);
        if (type == fourcc("GRUP")) {
            if (size < kHeader || pos + size > end) { setErr(error, "GRUP con tamaño inválido"); return false; }
            if (groupLabelIsForm(int32_t(rd32(h + 12)))) wr32(out, at + 8, m.id(rd32(h + 8)));
            if (!rewrite(in, pos + kHeader, pos + size, out, m, error)) return false;
            wr32(out, at + 4, uint32_t(out.size() - at));
            pos += size;
            continue;
        }
        if (pos + kHeader + size > end) { setErr(error, "registro " + fourccStr(type) + " truncado"); return false; }
        uint32_t flags = rd32(h + 8);
        const uint8_t* p = h + kHeader;
        size_t len = size;
        if (flags & 0x00040000) {
            if (len < 4 || !zlibInflate(p + 4, len - 4, scratch, rd32(p))) {
                setErr(error, "no se descomprime " + fourccStr(type));
                return false;
            }
            p = scratch.data();
            len = scratch.size();
        }
        wr32(out, at + 8, flags & ~0x00040000u);
        wr32(out, at + 12, m.id(rd32(h + 12)));
        size_t body = out.size();
        out.insert(out.end(), p, p + len);
        if (type != fourcc("TES4")) {
            // Subregistros: tipo, tamaño (XXXX para los de más de 64 KB) y datos
            size_t q = 0;
            uint32_t big = 0;
            while (q + 6 <= len) {
                uint32_t st = rd32(p + q);
                uint32_t sz = rd16(p + q + 4);
                q += 6;
                if (st == fourcc("XXXX") && sz == 4 && q + 4 <= len) {
                    big = rd32(p + q);
                    q += 4;
                    continue;
                }
                if (big) sz = big, big = 0;
                if (q + sz > len) break;
                if (st == fourcc("MODS") || st == fourcc("MO2S") || st == fourcc("MO3S") || st == fourcc("MO4S")) {
                    // Texturas alternativas: cuántas y, de cada una, largo del nombre, nombre, TXST y número. No van alineadas
                    size_t a = 4;
                    for (uint32_t n = sz >= 4 ? rd32(p + q) : 0; n && a + 4 <= sz; --n) {
                        const size_t name = rd32(p + q + a);
                        if (name > sz || a + 4 + name + 8 > sz) break;
                        a += 4 + name;
                        wr32(out, body + q + a, m.id(rd32(p + q + a)));
                        a += 8;
                    }
                } else if (st == fourcc("NVEX")) {
                    for (size_t k = 4; k + 6 <= sz; k += 10) wr32(out, body + q + k, m.id(rd32(p + q + k)));
                } else if (st == fourcc("NVDP")) {
                    for (size_t k = 0; k + 8 <= sz; k += 8) wr32(out, body + q + k, m.id(rd32(p + q + k)));
                } else if (!opaqueSub(st, type))
                    for (size_t k = 0; k + 4 <= sz; k += 4) {
                        uint32_t v = rd32(p + q + k), nv = m.word(v);
                        if (nv != v) wr32(out, body + q + k, nv);
                    }
                q += sz;
            }
        }
        wr32(out, at + 4, uint32_t(len));
        pos += kHeader + size;
    }
    return true;
}

}  // namespace

std::string fourccStr(uint32_t t) {
    char s[5] = {char(t), char(t >> 8), char(t >> 16), char(t >> 24), 0};
    return s;
}

bool EsmFile::load(const std::string& path, std::string* error) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) { setErr(error, "no se puede abrir " + path); return false; }
    return load(f, path, error);
}

bool EsmFile::load(FILE* f, const std::string& path, std::string* error) {
    path_ = path;
    if (!f) { setErr(error, "fichero no abierto"); return false; }
    files_.clear();
    records_.clear();
    groups_.clear();
    byId_.clear();
    byEdid_.clear();
    edidIndexed_ = false;
    files_.emplace_back();
    Plugin& pl = files_.back();
    pl.name = baseName(path);
    bool ok = readWhole(f, pl.data);
    if (!ok || pl.data.size() < kHeader || std::memcmp(pl.data.data(), "TES4", 4) != 0) {
        setErr(error, "no es un plugin de Fallout 3: " + path);
        return false;
    }
    pl.masters = mastersOf(pl.data);
    records_.reserve(pl.data.size() / 200);
    if (!parseRange(0, 0, pl.data.size(), -1, error)) return false;

    masters_ = pl.masters;

    byId_.reserve(records_.size());
    for (size_t i = 0; i < records_.size(); ++i) byId_.emplace(records_[i].formId, i);
    pl.stats.added = records_.size();
    setTextCharset(Charset::kWestern);
    findCharset(0);
    addOwnRecords(*this);
    return true;
}

// Basta con que una parte de los textos esté en cirílico: hay traducciones a medias, con nombres en inglés
void EsmFile::findCharset(size_t file) const {
    constexpr size_t kEnough = 200;
    size_t texts = 0, cyrillic = 0;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    for (const Record& r : records_) {
        if (r.file != file || (r.type != fourcc("INFO") && r.type != fourcc("WEAP") && r.type != fourcc("ARMO") && r.type != fourcc("MISC") &&
                               r.type != fourcc("ALCH") && r.type != fourcc("NOTE") && r.type != fourcc("QUST") && r.type != fourcc("MESG") &&
                               r.type != fourcc("TERM") && r.type != fourcc("DIAL")))
            continue;
        if (!subRecords(r, subs, scratch)) continue;
        for (const SubRecord& s : subs) {
            if (s.type != fourcc("FULL") && s.type != fourcc("DESC") && s.type != fourcc("NAM1")) continue;
            if (s.size < 4) continue;
            ++texts;
            cyrillic += looksCyrillic(s.data, s.size);
        }
        if (cyrillic >= kEnough) break;
    }
    if (cyrillic >= kEnough || (cyrillic >= 10 && cyrillic * 10 >= texts)) setTextCharset(Charset::kCyrillic);
}

bool EsmFile::addPlugin(const std::string& path, std::string* error) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) { setErr(error, "no se puede abrir " + path); return false; }
    return addPlugin(f, path, error);
}

bool EsmFile::addPlugin(FILE* f, const std::string& path, std::string* error) {
    if (!f) { setErr(error, "fichero no abierto"); return false; }
    if (files_.empty()) return load(f, path, error);
    const std::string name = baseName(path);
    if (pluginIndex(name) >= 0) {
        fclose(f);
        setErr(error, name + " ya está cargado");
        return false;
    }
    if (files_.size() >= 255) { fclose(f); setErr(error, "demasiados plugins"); return false; }
    std::vector<uint8_t> raw;
    if (!readWhole(f, raw) || raw.size() < kHeader || std::memcmp(raw.data(), "TES4", 4) != 0) {
        setErr(error, "no es un plugin de Fallout 3: " + path);
        return false;
    }
    // Índices locales -> orden de carga: másters (tienen que estar cargados) y el propio plugin
    Remap m;
    for (int i = 0; i < 256; ++i) m.map[i] = uint8_t(i);
    std::vector<std::string> masters = mastersOf(raw);
    for (size_t i = 0; i < masters.size(); ++i) {
        int gi = pluginIndex(masters[i]);
        if (gi < 0) { setErr(error, name + " necesita " + masters[i] + ", que no está cargado"); return false; }
        m.map[i] = uint8_t(gi);
    }
    const uint16_t file = uint16_t(files_.size());
    m.own = uint8_t(masters.size());
    m.map[m.own] = uint8_t(file);
    m.localCount = masters.size() + 1;
    std::function<bool(uint32_t)> exists = [this](uint32_t id) { return byId_.count(id) != 0; };
    m.exists = &exists;
    // Registros propios del plugin (formID con su índice local), para reconocerlos en los datos
    if (!m.identity()) {
        std::vector<std::pair<size_t, size_t>> stack{{0, raw.size()}};
        while (!stack.empty()) {
            auto [pos, end] = stack.back();
            stack.pop_back();
            while (pos + kHeader <= end) {
                uint32_t type = rd32(&raw[pos]), size = rd32(&raw[pos + 4]);
                if (type == fourcc("GRUP")) {
                    if (size < kHeader || pos + size > end) break;
                    stack.push_back({pos + kHeader, pos + size});
                    pos += size;
                    continue;
                }
                uint32_t id = rd32(&raw[pos + 12]);
                if ((id >> 24) == m.own) m.ownLow.insert(id & 0xFFFFFF);
                pos += kHeader + size;
            }
        }
    }
    Plugin pl;
    pl.name = name;
    pl.masters = masters;
    pl.data.reserve(raw.size() * 2);
    if (!rewrite(raw, 0, raw.size(), pl.data, m, error)) {
        if (error) *error = name + ": " + *error;
        return false;
    }
    raw.clear();
    raw.shrink_to_fit();
    files_.push_back(std::move(pl));
    Plugin& P = files_.back();
    P.stats.remapped = m.words;

    // Los registros nuevos van detrás; los que sustituyen a uno ya cargado ocupan su sitio
    size_t first = records_.size();
    if (!parseRange(file, 0, P.data.size(), -1, error)) {
        records_.resize(first);
        files_.pop_back();
        return false;
    }
    std::vector<Record> added(records_.begin() + std::ptrdiff_t(first), records_.end());
    records_.resize(first);
    for (const Record& r : added) {
        if (r.type == fourcc("TES4")) continue;
        auto it = byId_.find(r.formId);
        if (it != byId_.end()) {
            records_[it->second] = r;
            ++P.stats.overridden;
        } else {
            byId_.emplace(r.formId, records_.size());
            records_.push_back(r);
            ++P.stats.added;
        }
    }
    byEdid_.clear();
    edidIndexed_ = false;
    return true;
}

std::vector<std::string> EsmFile::plugins() const {
    std::vector<std::string> out;
    for (const Plugin& p : files_) out.push_back(p.name);
    return out;
}

int EsmFile::pluginIndex(const std::string& name) const {
    std::string n = lower(baseName(name));
    for (size_t i = 0; i < files_.size(); ++i)
        if (lower(files_[i].name) == n) return int(i);
    return -1;
}

bool EsmFile::parseRange(uint16_t file, size_t pos, size_t end, int32_t parent, std::string* error) {
    const std::vector<uint8_t>& data = files_[file].data;
    while (pos < end) {
        if (pos + kHeader > end) { setErr(error, "cabecera truncada en " + std::to_string(pos)); return false; }
        const uint8_t* h = &data[pos];
        uint32_t type = rd32(h);
        uint32_t size = rd32(h + 4);
        if (type == fourcc("GRUP")) {
            if (size < kHeader || pos + size > end) { setErr(error, "GRUP con tamaño inválido en " + std::to_string(pos)); return false; }
            int32_t idx = int32_t(groups_.size());
            groups_.push_back({rd32(h + 8), int32_t(rd32(h + 12)), uint32_t(pos), size, parent, file});
            if (!parseRange(file, pos + kHeader, pos + size, idx, error)) return false;
            pos += size;
        } else {
            if (pos + kHeader + size > end) { setErr(error, "registro " + fourccStr(type) + " truncado en " + std::to_string(pos)); return false; }
            records_.push_back({type, rd32(h + 8), rd32(h + 12), uint32_t(pos), size, parent, file});
            pos += kHeader + size;
        }
    }
    return true;
}

const Record* EsmFile::byFormId(uint32_t id) const {
    if (auto it = byId_.find(id); it != byId_.end()) return &records_[it->second];
    if (auto it = ownId_.find(id); it != ownId_.end()) return &own_[it->second];
    return nullptr;
}

void EsmFile::addOwn(uint32_t type, uint32_t formId, const std::vector<uint8_t>& subRecords, uint32_t inCell, uint32_t flags) {
    const uint32_t at = uint32_t(ownData_.size());
    ownData_.resize(at + kHeader);  // sin cabecera de verdad: todo lo que dice está en Record
    ownData_.insert(ownData_.end(), subRecords.begin(), subRecords.end());
    int32_t group = -1;
    if (inCell) {
        for (size_t g = groups_.size(); g-- > 0 && groups_[g].file == kOwnFile && group < 0;)
            if (groups_[g].label == inCell) group = int32_t(g);
        if (group < 0) {
            const Record* cell = byFormId(inCell);
            group = int32_t(groups_.size());
            groups_.push_back({inCell, kGroupCellChildren, 0, 0, cell ? cell->parentGroup : -1, kOwnFile});
        }
    }
    ownId_.emplace(formId, own_.size());
    own_.push_back({type, flags, formId, at, uint32_t(subRecords.size()), group, kOwnFile});
}

const Record* EsmFile::byEditorId(const std::string& edid) const {
    // Lo pueden pedir a la vez el hilo de carga y el de dibujo: lo hace el primero, y el otro espera
    static std::mutex making;
    if (std::unique_lock<std::mutex> lock(making); !edidIndexed_) {
        std::vector<uint8_t> scratch;
        for (size_t i = 0; i < records_.size(); ++i) {
            std::string e = editorId(records_[i], scratch);
            if (!e.empty()) byEdid_.emplace(lower(e), i);
        }
        edidIndexed_ = true;
    }
    if (auto it = byEdid_.find(lower(edid)); it != byEdid_.end()) return &records_[it->second];
    for (const Record& r : own_)
        if (lower(editorId(r)) == lower(edid)) return &r;
    return nullptr;
}

bool EsmFile::subRecords(const Record& r, std::vector<SubRecord>& out, std::vector<uint8_t>& scratch) const {
    out.clear();
    const uint8_t* p = recordData(r) + kHeader;
    size_t len = r.dataSize;
    if (r.compressed()) {
        if (len < 4) return false;
        if (!zlibInflate(p + 4, len - 4, scratch, rd32(p))) return false;
        p = scratch.data();
        len = scratch.size();
    }
    size_t pos = 0;
    uint32_t bigSize = 0;  // XXXX: el siguiente subregistro mide más de 65535 bytes
    while (pos + 6 <= len) {
        uint32_t type = rd32(p + pos);
        uint32_t sz = rd16(p + pos + 4);
        pos += 6;
        if (type == fourcc("XXXX") && sz == 4 && pos + 4 <= len) {
            bigSize = rd32(p + pos);
            pos += 4;
            continue;
        }
        if (bigSize) { sz = bigSize; bigSize = 0; }
        if (pos + sz > len) return false;
        out.push_back({type, p + pos, sz});
        pos += sz;
    }
    return pos == len;
}

std::string EsmFile::editorId(const Record& r) const {
    std::vector<uint8_t> scratch;
    return editorId(r, scratch);
}

std::string EsmFile::editorId(const Record& r, std::vector<uint8_t>& scratch) const {
    // EDID, si lo hay, es el primer subregistro: de los comprimidos basta con el principio (los terrenos y las mallas de
    // navegación son grandes, y descomprimirlos enteros eran segundos)
    const uint8_t* p = recordData(r) + kHeader;
    size_t size = r.dataSize;
    if (r.compressed()) {
        if (size < 4) return {};
        const uint8_t* packed = p + 4;
        const size_t packedSize = size - 4;
        if (!zlibInflateHead(packed, packedSize, scratch, 6)) return {};
        if (scratch.size() >= 6 && rd32(scratch.data()) == fourcc("EDID") &&
            !zlibInflateHead(packed, packedSize, scratch, 6u + rd16(scratch.data() + 4)))
            return {};
        p = scratch.data(), size = scratch.size();
    }
    if (size < 6 || rd32(p) != fourcc("EDID")) return {};
    const size_t sz = rd16(p + 4);
    if (6 + sz > size) return {};
    const char* text = reinterpret_cast<const char*>(p + 6);
    return std::string(text, strnlen(text, sz));
}

std::vector<const Record*> EsmFile::cellChildren(const Record& cell) const {
    std::vector<const Record*> out;
    // El GRUP de hijos (tipo 6) lleva como etiqueta el formID de la celda. Cada plugin que toca la celda trae el
    // suyo; una referencia sustituida por un plugin posterior ya no está en el del anterior (records_ guarda solo
    // la versión que gana), así que no sale dos veces.
    std::vector<const Group*> gs;
    for (const Group& g : groups_)
        if (g.type == kGroupCellChildren && g.label == cell.formId) gs.push_back(&g);
    if (gs.empty()) return out;
    for (const Record& r : records_)
        for (const Group* g : gs)
            if (r.file == g->file && r.fileOffset >= g->fileOffset && r.fileOffset < g->fileOffset + g->size) {
                out.push_back(&r);
                break;
            }
    for (const Record& r : own_)
        if (r.parentGroup >= 0 && groups_[size_t(r.parentGroup)].label == cell.formId) out.push_back(&r);
    return out;
}

const Record* EsmFile::cellOf(const Record& ref) const {
    for (int32_t g = ref.parentGroup; g >= 0; g = groups_[size_t(g)].parent) {
        const Group& G = groups_[size_t(g)];
        if (G.type == kGroupCellChildren || G.type == kGroupCellPersistent || G.type == kGroupCellTemporary ||
            G.type == kGroupCellVisibleDistant)
            return byFormId(G.label);
    }
    return nullptr;
}

bool EsmFile::inWorldspace(const Record& ref) const {
    for (int32_t g = ref.parentGroup; g >= 0; g = groups_[size_t(g)].parent)
        if (groups_[size_t(g)].type == kGroupWorldChildren) return true;
    return false;
}

uint32_t EsmFile::worldOf(const Record& ref) const {
    for (int32_t g = ref.parentGroup; g >= 0; g = groups_[size_t(g)].parent)
        if (groups_[size_t(g)].type == kGroupWorldChildren) return groups_[size_t(g)].label;
    return 0;
}

}  // namespace f3
