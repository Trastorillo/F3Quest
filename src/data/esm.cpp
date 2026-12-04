#include "esm.h"

#include <cstdio>
#include <cstring>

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
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    data_.resize(size_t(len));
    bool ok = fread(data_.data(), 1, data_.size(), f) == data_.size();
    fclose(f);
    if (!ok || data_.size() < kHeader || std::memcmp(data_.data(), "TES4", 4) != 0) {
        setErr(error, "no es un plugin de Fallout 3: " + path);
        return false;
    }
    records_.reserve(data_.size() / 200);
    if (!parseRange(0, data_.size(), -1, error)) return false;

    // Másters de la cabecera TES4
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (subRecords(records_[0], subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc("MAST")) masters_.emplace_back(reinterpret_cast<const char*>(s.data));

    byId_.reserve(records_.size());
    for (size_t i = 0; i < records_.size(); ++i) byId_.emplace(records_[i].formId, i);
    return true;
}

bool EsmFile::parseRange(size_t pos, size_t end, int32_t parent, std::string* error) {
    while (pos < end) {
        if (pos + kHeader > end) { setErr(error, "cabecera truncada en " + std::to_string(pos)); return false; }
        const uint8_t* h = &data_[pos];
        uint32_t type = rd32(h);
        uint32_t size = rd32(h + 4);
        if (type == fourcc("GRUP")) {
            if (size < kHeader || pos + size > end) { setErr(error, "GRUP con tamaño inválido en " + std::to_string(pos)); return false; }
            int32_t idx = int32_t(groups_.size());
            groups_.push_back({rd32(h + 8), int32_t(rd32(h + 12)), uint32_t(pos), size, parent});
            if (!parseRange(pos + kHeader, pos + size, idx, error)) return false;
            pos += size;
        } else {
            if (pos + kHeader + size > end) { setErr(error, "registro " + fourccStr(type) + " truncado en " + std::to_string(pos)); return false; }
            records_.push_back({type, rd32(h + 8), rd32(h + 12), uint32_t(pos), size, parent});
            pos += kHeader + size;
        }
    }
    return true;
}

const Record* EsmFile::byFormId(uint32_t id) const {
    auto it = byId_.find(id);
    return it == byId_.end() ? nullptr : &records_[it->second];
}

const Record* EsmFile::byEditorId(const std::string& edid) const {
    if (!edidIndexed_) {
        for (size_t i = 0; i < records_.size(); ++i) {
            std::string e = editorId(records_[i]);
            if (!e.empty()) byEdid_.emplace(lower(e), i);
        }
        edidIndexed_ = true;
    }
    auto it = byEdid_.find(lower(edid));
    return it == byEdid_.end() ? nullptr : &records_[it->second];
}

bool EsmFile::subRecords(const Record& r, std::vector<SubRecord>& out, std::vector<uint8_t>& scratch) const {
    out.clear();
    const uint8_t* p = &data_[r.fileOffset + kHeader];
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
    // EDID casi siempre es el primer subregistro: se lee sin descomprimir si se puede.
    if (!r.compressed()) {
        const uint8_t* p = &data_[r.fileOffset + kHeader];
        if (r.dataSize >= 6 && rd32(p) == fourcc("EDID")) {
            uint16_t sz = rd16(p + 4);
            if (6u + sz <= r.dataSize && sz > 0) return std::string(reinterpret_cast<const char*>(p + 6), strnlen(reinterpret_cast<const char*>(p + 6), sz));
        }
        return {};
    }
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!subRecords(r, subs, scratch)) return {};
    for (const SubRecord& s : subs)
        if (s.type == fourcc("EDID")) return std::string(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size));
    return {};
}

std::vector<const Record*> EsmFile::cellChildren(const Record& cell) const {
    std::vector<const Record*> out;
    // El GRUP de hijos (tipo 6) lleva como etiqueta el formID de la celda.
    for (size_t gi = 0; gi < groups_.size(); ++gi) {
        const Group& g = groups_[gi];
        if (g.type != kGroupCellChildren || g.label != cell.formId) continue;
        for (const Record& r : records_) {
            if (r.fileOffset < g.fileOffset || r.fileOffset >= g.fileOffset + g.size) continue;
            out.push_back(&r);
        }
        break;
    }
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
