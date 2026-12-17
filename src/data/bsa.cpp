#include "bsa.h"

#include <cstring>

#include "inflate.h"

namespace f3 {
namespace {

// Indicadores del archivo (cabecera BSA de Fallout 3)
constexpr uint32_t kHasDirNames = 0x1;
constexpr uint32_t kHasFileNames = 0x2;
constexpr uint32_t kCompressedByDefault = 0x4;
constexpr uint32_t kEmbeddedNames = 0x100;  // cada fichero empieza con su ruta (bstring)
constexpr uint32_t kSizeToggleCompress = 0x40000000;

#ifdef _WIN32
int seek64(FILE* f, int64_t off) { return _fseeki64(f, off, SEEK_SET); }
#else
int seek64(FILE* f, int64_t off) { return fseeko(f, off, SEEK_SET); }
#endif

bool readAll(FILE* f, void* dst, size_t n) { return fread(dst, 1, n, f) == n; }

uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }

void setErr(std::string* e, const std::string& msg) {
    if (e) *e = msg;
}

}  // namespace

BsaArchive::~BsaArchive() {
    if (f_) fclose(f_);
}

std::string BsaArchive::normalize(const std::string& path) {
    std::string s = path;
    for (char& c : s) {
        if (c == '/') c = '\\';
        else if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    }
    while (!s.empty() && s[0] == '\\') s.erase(0, 1);
    return s;
}

bool BsaArchive::open(const std::string& file, std::string* error) {
    FILE* f = fopen(file.c_str(), "rb");
    if (!f) { setErr(error, "no se puede abrir " + file); return false; }
    return open(f, error);
}

bool BsaArchive::open(FILE* f, std::string* error) {
    if (!f) { setErr(error, "fichero no abierto"); return false; }
    if (f_) fclose(f_);
    f_ = f;

    uint8_t h[36];
    if (!readAll(f_, h, 36) || std::memcmp(h, "BSA\0", 4) != 0) {
        setErr(error, "no es un BSA");
        return false;
    }
    uint32_t version = rd32(h + 4), folderOff = rd32(h + 8);
    archiveFlags_ = rd32(h + 12);
    uint32_t folderCount = rd32(h + 16), fileCount = rd32(h + 20);
    uint32_t totalFileNameLen = rd32(h + 28);
    if (version != 104) { setErr(error, "versión de BSA no soportada: " + std::to_string(version)); return false; }
    if (!(archiveFlags_ & kHasDirNames) || !(archiveFlags_ & kHasFileNames)) {
        setErr(error, "BSA sin nombres de carpeta o fichero");
        return false;
    }

    // Registros de carpeta: hash(8) + nº de ficheros(4) + desplazamiento(4)
    std::vector<uint8_t> folders(size_t(folderCount) * 16);
    if (seek64(f_, folderOff) != 0 || !readAll(f_, folders.data(), folders.size())) {
        setErr(error, "registros de carpeta truncados");
        return false;
    }

    // Tras los registros de carpeta: por cada carpeta, su nombre (bstring) y sus registros de fichero.
    struct Pending { std::string dir; uint32_t size, offset; };
    std::vector<Pending> pending;
    pending.reserve(fileCount);
    for (uint32_t i = 0; i < folderCount; ++i) {
        uint32_t count = rd32(&folders[i * 16 + 8]);
        uint8_t nameLen;
        if (!readAll(f_, &nameLen, 1)) { setErr(error, "nombre de carpeta truncado"); return false; }
        std::string dir(nameLen, '\0');
        if (nameLen && !readAll(f_, &dir[0], nameLen)) { setErr(error, "nombre de carpeta truncado"); return false; }
        if (!dir.empty() && dir.back() == '\0') dir.pop_back();
        std::vector<uint8_t> recs(size_t(count) * 16);
        if (!readAll(f_, recs.data(), recs.size())) { setErr(error, "registros de fichero truncados"); return false; }
        for (uint32_t j = 0; j < count; ++j)
            pending.push_back({dir, rd32(&recs[j * 16 + 8]), rd32(&recs[j * 16 + 12])});
    }

    // Bloque de nombres de fichero: cadenas terminadas en cero, en el mismo orden.
    std::vector<char> names(totalFileNameLen);
    if (!readAll(f_, names.data(), names.size())) { setErr(error, "nombres de fichero truncados"); return false; }
    size_t p = 0;
    entries_.reserve(pending.size());
    for (const Pending& pe : pending) {
        if (p >= names.size()) { setErr(error, "faltan nombres de fichero"); return false; }
        std::string name(&names[p]);
        p += name.size() + 1;
        Entry e;
        e.path = normalize(pe.dir.empty() ? name : pe.dir + "\\" + name);
        e.offset = pe.offset;
        e.size = pe.size & ~(kSizeToggleCompress | 0x80000000u);
        e.compressed = ((archiveFlags_ & kCompressedByDefault) != 0) != ((pe.size & kSizeToggleCompress) != 0);
        index_[e.path] = entries_.size();
        entries_.push_back(std::move(e));
    }
    return true;
}

const BsaArchive::Entry* BsaArchive::find(const std::string& path) const {
    auto it = index_.find(normalize(path));
    return it == index_.end() ? nullptr : &entries_[it->second];
}

bool BsaArchive::read(const Entry& e, std::vector<uint8_t>& out, std::string* error) const {
    std::vector<uint8_t> raw(e.size);
    std::unique_lock<std::mutex> lk(mu_);
    const bool got = seek64(f_, e.offset) == 0 && readAll(f_, raw.data(), raw.size());
    lk.unlock();
    if (!got) {
        setErr(error, "datos truncados: " + e.path);
        return false;
    }
    size_t skip = 0;
    if (archiveFlags_ & kEmbeddedNames) {
        if (raw.empty()) { setErr(error, "fichero vacío: " + e.path); return false; }
        skip = 1 + size_t(raw[0]);
    }
    if (!e.compressed) {
        out.assign(raw.begin() + skip, raw.end());
        return true;
    }
    if (raw.size() < skip + 4) { setErr(error, "fichero comprimido truncado: " + e.path); return false; }
    uint32_t origSize = rd32(&raw[skip]);
    if (origSize == 0) {  // fichero vacío: solo trae el tamaño
        out.clear();
        return true;
    }
    if (!zlibInflate(&raw[skip + 4], raw.size() - skip - 4, out, origSize)) {
        setErr(error, "error al descomprimir " + e.path);
        return false;
    }
    return true;
}

}  // namespace f3
