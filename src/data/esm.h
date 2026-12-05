// Lector de plugins ESM/ESP de Fallout 3 (formato TES4, cabeceras de 24 bytes).
#pragma once
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace f3 {

inline constexpr uint32_t fourcc(const char (&s)[5]) {
    return uint32_t(uint8_t(s[0])) | (uint32_t(uint8_t(s[1])) << 8) | (uint32_t(uint8_t(s[2])) << 16) |
           (uint32_t(uint8_t(s[3])) << 24);
}
std::string fourccStr(uint32_t t);

// Tipos de GRUP
enum GroupType : int32_t {
    kGroupTop = 0,
    kGroupWorldChildren = 1,
    kGroupInteriorBlock = 2,
    kGroupInteriorSubBlock = 3,
    kGroupExteriorBlock = 4,
    kGroupExteriorSubBlock = 5,
    kGroupCellChildren = 6,
    kGroupTopicChildren = 7,
    kGroupCellPersistent = 8,
    kGroupCellTemporary = 9,
    kGroupCellVisibleDistant = 10,
};

struct SubRecord {
    uint32_t type;
    const uint8_t* data;
    uint32_t size;
};

struct Record {
    uint32_t type;
    uint32_t flags;
    uint32_t formId;
    uint32_t fileOffset;  // inicio de la cabecera en el fichero
    uint32_t dataSize;    // tamaño en disco (comprimido si lo está)
    int32_t parentGroup;  // índice en EsmFile::groups(), -1 si ninguno

    bool compressed() const { return (flags & 0x00040000) != 0; }
};

struct Group {
    uint32_t label;  // según el tipo: tipo de registro, formID o coordenadas
    int32_t type;
    uint32_t fileOffset;
    uint32_t size;  // incluye la cabecera
    int32_t parent;
};

class EsmFile {
public:
    bool load(const std::string& path, std::string* error = nullptr);
    // Con un fichero ya abierto; lo lee entero y lo cierra.
    bool load(FILE* f, const std::string& name, std::string* error = nullptr);

    const std::vector<Record>& records() const { return records_; }
    const std::vector<Group>& groups() const { return groups_; }
    const std::string& path() const { return path_; }
    const std::vector<std::string>& masters() const { return masters_; }

    const Record* byFormId(uint32_t id) const;
    const Record* byEditorId(const std::string& edid) const;  // sin distinguir mayúsculas

    // Devuelve los subregistros (descomprimiendo si hace falta). scratch guarda los datos descomprimidos.
    bool subRecords(const Record& r, std::vector<SubRecord>& out, std::vector<uint8_t>& scratch) const;
    std::string editorId(const Record& r) const;

    // Registros hijos de una celda (persistentes, temporales, lejanos): los que cuelgan del GRUP tipo 6
    // que sigue a la celda.
    std::vector<const Record*> cellChildren(const Record& cell) const;
    // Celda a la que pertenece una referencia (subiendo por sus GRUP), o nullptr.
    const Record* cellOf(const Record& ref) const;
    // true si la referencia cuelga de un espacio de mundo (celda exterior)
    bool inWorldspace(const Record& ref) const;
    // formID del espacio de mundo (WRLD) del que cuelga el registro, o 0 si no cuelga de ninguno
    uint32_t worldOf(const Record& ref) const;

private:
    bool parseRange(size_t begin, size_t end, int32_t parent, std::string* error);

    std::string path_;
    std::vector<uint8_t> data_;
    std::vector<Record> records_;
    std::vector<Group> groups_;
    std::vector<std::string> masters_;
    std::unordered_map<uint32_t, size_t> byId_;
    mutable std::unordered_map<std::string, size_t> byEdid_;
    mutable bool edidIndexed_ = false;
};

}  // namespace f3
