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
    uint16_t file = 0;    // plugin del que viene (índice en EsmFile::plugins())

    bool compressed() const { return (flags & 0x00040000) != 0; }
};

// Lo que está puesto en una celda: objetos, personajes, criaturas y minas armadas (PGRE: su base es el proyectil)
constexpr bool isPlacedType(uint32_t t) { return t == fourcc("REFR") || t == fourcc("ACHR") || t == fourcc("ACRE") || t == fourcc("PGRE"); }

struct Group {
    uint32_t label;  // según el tipo: tipo de registro, formID o coordenadas
    int32_t type;
    uint32_t fileOffset;
    uint32_t size;  // incluye la cabecera
    int32_t parent;
    uint16_t file = 0;  // plugin del que viene
};

// Uno o varios plugins (Fallout3.esm y los DLC) vistos como un solo juego:
//   - load() lee el primero (Fallout3.esm) y addPlugin() añade los demás en el orden de carga del juego;
//   - los formID de cada plugin se pasan al orden de carga: el byte alto es el índice del plugin (00 Fallout3.esm,
//     01 el siguiente...). Los de sus másters se quedan como están en el máster;
//   - un registro que ya existía (mismo formID) se sustituye en su sitio: records() trae solo la versión que gana,
//     en el orden del juego base, y lo nuevo va detrás;
//   - los hijos de una celda son los de todos los plugins que la tocan (cellChildren).
// Para que los formID que hay dentro de los subregistros también vayan en el orden de carga, addPlugin() reescribe
// el plugin en memoria: descomprime los registros y cambia cada palabra de 4 bytes alineada que tenga el índice
// local de un plugin que no coincide con su orden de carga y nombre un registro que existe (las de datos binarios
// grandes, como mallas de navegación o alturas del terreno, no se tocan).
class EsmFile {
public:
    bool load(const std::string& path, std::string* error = nullptr);
    // Con un fichero ya abierto; lo lee entero y lo cierra.
    bool load(FILE* f, const std::string& name, std::string* error = nullptr);
    // Añade un plugin detrás de los cargados. Sus másters tienen que estar ya cargados.
    bool addPlugin(const std::string& path, std::string* error = nullptr);
    bool addPlugin(FILE* f, const std::string& name, std::string* error = nullptr);

    // Plugins cargados, en orden de carga (nombre del fichero, sin carpeta)
    std::vector<std::string> plugins() const;
    // Índice de carga de un plugin por su nombre (sin distinguir mayúsculas), -1 si no está cargado
    int pluginIndex(const std::string& name) const;
    // Cifras de la última carga de un plugin: registros nuevos, sustituidos y palabras renumeradas
    struct PluginStats {
        size_t added = 0, overridden = 0, remapped = 0;
    };
    const PluginStats& pluginStats(size_t i) const { return files_[i].stats; }

    const std::vector<Record>& records() const { return records_; }
    const std::vector<Group>& groups() const { return groups_; }
    // Un registro que no es de ningún fichero (data/own_records.h): se encuentra por su formID o su nombre, y no está en records()
    // inCell: la celda en la que está puesto, del juego o propia (cellChildren, cellOf y worldOf lo cuentan)
    void addOwn(uint32_t type, uint32_t formId, const std::vector<uint8_t>& subRecords, uint32_t inCell = 0, uint32_t flags = 0);
    const std::vector<Record>& own() const { return own_; }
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
    void findCharset(size_t file) const;  // pone la página de códigos de los textos (data/charset.h)
    struct Plugin {
        std::string name;
        std::vector<uint8_t> data;
        std::vector<std::string> masters;
        PluginStats stats;
    };
    std::string editorId(const Record& r, std::vector<uint8_t>& scratch) const;
    bool parseRange(uint16_t file, size_t begin, size_t end, int32_t parent, std::string* error);
    const uint8_t* recordData(const Record& r) const { return r.file == kOwnFile ? &ownData_[r.fileOffset] : &files_[r.file].data[r.fileOffset]; }

    std::string path_;
    std::vector<Plugin> files_;
    std::vector<Record> records_;
    static constexpr uint16_t kOwnFile = 0xFFFF;
    std::vector<Record> own_;
    std::unordered_map<uint32_t, size_t> ownId_;
    std::vector<uint8_t> ownData_;
    std::vector<Group> groups_;
    std::vector<std::string> masters_;
    std::unordered_map<uint32_t, size_t> byId_;
    mutable std::unordered_map<std::string, size_t> byEdid_;
    mutable bool edidIndexed_ = false;
};

}  // namespace f3
