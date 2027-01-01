// Partidas del Fallout 3 de PC (.fos): lo que hace falta para seguirlas aquí. Para devolverlas al PC, fos_write.h cambia
// trozos de una que ya había: por eso lo leído dice también dónde estaba (los ...At, desde el principio de los datos de su forma).
//
// El fichero es: "FO3SAVEGAME", una cabecera con lo que enseña la lista (nombre, nivel, foto), los plugins con los que se
// guardó, una tabla con dónde está cada parte, datos globales (dónde está el jugador, las globales, las estadísticas),
// las "formas cambiadas" (referencias, misiones, personajes...: solo lo que ya no está como en el ESM) y una lista de
// formID a la que apuntan las referencias, que en el resto del fichero ocupan 3 bytes:
//   dos bits altos 0: índice en esa lista (0 = nada); 1: formID de Fallout3.esm; 2: creada en la partida (FFxxxxxx).
// Casi todos los campos acaban en '|', y eso sirve para saber si se está leyendo donde toca. Las cuentas de las listas van
// en 1, 2 o 4 bytes (los dos bits bajos dicen cuántos). Lo que no se entiende se salta.
//
// El formato lo documentan las definiciones de xEdit (https://github.com/TES5Edit/TES5Edit).
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace f3 {

class EsmFile;

struct FosForm {
    // Los tipos de forma cambiada que se usan
    enum Type : uint8_t { kRefr = 0, kAchr, kAcre, kCell = 7, kInfo, kQust, kNpc, kCrea, kNote = 31, kClas = 33, kFact = 34, kFlst = 37, kLvli = 40, kWatr = 41 };
    uint32_t id = 0;     // en el orden de carga de aquí; 0: de un plugin que no está
    uint32_t flags = 0;  // qué ha cambiado
    uint8_t type = 0, version = 0;
    size_t at = 0;       // dónde empieza su cabecera en el fichero
    const uint8_t* data = nullptr;
    size_t size = 0;
    bool created() const { return (id >> 24) == 0xFF; }
    bool has(int bit) const { return (flags >> bit & 1) != 0; }
};

class FosFile {
public:
    // bytes tiene que seguir vivo mientras se use. Solo la cabecera y la foto: no hace falta el ESM
    bool open(const std::vector<uint8_t>& bytes, std::string* error = nullptr);
    // Lo demás, con los formID pasados al orden de carga de esm
    bool read(const EsmFile& esm, std::string* error = nullptr);

    std::string player, title, place;  // UTF-8
    int level = 1;
    double played = 0;                 // segundos
    int shotW = 0, shotH = 0;
    const uint8_t* shot = nullptr;     // RGB
    std::vector<std::string> plugins;
    int formVersion = 0;

    std::vector<FosForm> forms;
    std::vector<std::pair<uint32_t, float>> globals;
    std::vector<uint32_t> stats;       // las del Pip-Boy, en su orden
    uint32_t world = 0, cell = 0;      // dónde está el jugador (world 0: en un interior)
    float pos[3] = {0, 0, 0};
    uint32_t missing = 0;              // formas de plugins que no están

    uint32_t form(uint32_t ref) const;  // de la referencia de 3 bytes al formID

private:
    friend class FosPatch;
    const std::vector<uint8_t>* bytes_ = nullptr;
    size_t table_ = 0, head_ = 0;  // la tabla de dónde está cada parte; la cabecera, sin la foto
    std::vector<uint32_t> ids_;
};

// Lector de los datos de una forma. En cuanto algo no cuadra (falta un '|', se acaba), ok() es false y todo da 0
class FosReader {
public:
    FosReader(const FosFile& f, const uint8_t* p, size_t n) : file_(&f), start_(p), p_(p), end_(p + n) {}
    FosReader(const FosFile& f, const FosForm& x) : FosReader(f, x.data, x.size) {}
    bool ok() const { return !bad_; }
    void fail() { bad_ = true; }
    size_t at() const { return size_t(p_ - start_); }
    size_t left() const { return size_t(end_ - p_); }
    void seek(size_t at) { bad_ = at > size_t(end_ - start_); if (!bad_) p_ = start_ + at; }
    void skip(size_t n) { if (take(n)) p_ += n; }
    void bar() { if (take(1) && *p_++ != '|') bad_ = true; }
    template <class T> T raw() {  // sin '|'
        T v{};
        if (take(sizeof(T))) { copy(&v, sizeof(T)); p_ += sizeof(T); }
        return v;
    }
    template <class T> T get() { T v = raw<T>(); bar(); return bad_ ? T{} : v; }  // y su '|'
    uint32_t rawRef() { if (!take(3)) return 0; const uint32_t r = uint32_t(p_[0]) << 16 | uint32_t(p_[1]) << 8 | p_[2]; p_ += 3; return file_->form(r); }
    uint32_t ref() { const uint32_t r = rawRef(); bar(); return bad_ ? 0 : r; }
    uint32_t count();       // de una lista, con su '|'. Nunca más de lo que cabe
    std::string text();     // u16, '|', letras, '|' (vacía: sin el segundo). UTF-8

private:
    bool take(size_t n) { if (bad_ || size_t(end_ - p_) < n) bad_ = true; return !bad_; }
    void copy(void* to, size_t n) const;
    const FosFile* file_;
    const uint8_t *start_, *p_, *end_;
    bool bad_ = false;
};

// ---- Trozos que salen en varias formas

struct FosVars {              // variables de un guion
    uint32_t script = 0;
    std::vector<std::pair<uint32_t, double>> values;  // las que son referencias, con su formID
    std::vector<size_t> starts;  // dónde empieza cada una
    size_t tail = 0;             // y lo que va detrás de la lista
};
void readFosVars(FosReader& r, int version, FosVars& out);

struct FosStack {             // unos cuantos iguales de un objeto
    int count = 1;
    float health = -1;        // < 0: como nuevo
    bool worn = false;
    size_t from = 0, to = 0, healthAt = 0;  // healthAt 0: no lo dice
};
struct FosItem {
    uint32_t form = 0;
    int delta = 0;            // sobre lo que trae el que lo lleva en los datos
    std::vector<FosStack> stacks;
    size_t from = 0, to = 0;
};
bool readFosItems(FosReader& r, int version, std::vector<FosItem>& out);

struct FosExtras {
    FosVars vars;
    bool hasVars = false, hasLock = false, hasFactions = false, worn = false;
    int lockLevel = 0, marker = -1, count = 0;
    uint32_t lockKey = 0, owner = 0, base = 0;
    uint8_t lockFlags = 0;
    float health = -1, objectHealth = -1;
    std::vector<std::pair<uint32_t, int>> factions;
    int last = -1;            // el último dato que se empezó a leer
    std::vector<std::pair<uint8_t, size_t>> parts;  // cada dato y dónde empieza
    size_t healthAt = 0;
    bool whole = true;        // false: hay algo que no se sabe leer, y lo de detrás se ha perdido
};
void readFosExtras(FosReader& r, int version, FosExtras& out);

// Dónde empieza cada trozo de una referencia, esté o no: sitio, marcas, tamaño, datos, objetos y lo de detrás
struct FosBody {
    size_t process = 0, flags = 0, scale = 0, extras = 0, items = 0, tail = 0;
    bool whole = false;  // false: no se ha podido seguir hasta el final
};

// Lo que ha cambiado de una referencia (o de un personaje: actor, y su base para encontrar si está muerto)
constexpr uint32_t kFosObjectExtras = 0xA4021C40, kFosActorExtras = 0xA4061840;  // marcas con las que hay lista de datos
struct FosRef {
    FosBody at;
    size_t lifeAt = 0, mateAt = 0;  // 0: no se han encontrado. lifeAt: donde va el estado, lo diga o no
    bool moved = false, hasFlags = false, hasInventory = false, hasScale = false;
    uint32_t place[2] = {0, 0};  // CELL o WRLD: donde estaba y donde está (0: no lo dice)
    uint32_t base = 0;           // solo en las creadas en la partida
    float pos[3] = {0, 0, 0}, rot[3] = {0, 0, 0}, scale = 1;
    uint32_t flags = 0;          // las del registro: 0x20 borrada, 0x800 desactivada
    FosExtras extra;
    std::vector<FosItem> items;
    int life = -1;               // -1: no se sabe; 0 vivo, 1 muriéndose, 2 muerto, 3 inconsciente, 5 atado
    int teammate = -1;
};
FosRef readFosRef(const FosFile& f, const FosForm& x, uint32_t base);

struct FosQuest {
    int flags = -1;              // 1 en marcha, 2 completada, 0x40 fallida
    float delay = -1;
    bool hasStages = false, hasVars = false;
    std::vector<std::pair<uint32_t, uint32_t>> objectives;  // número, 1 a la vista | 2 hecho
    std::vector<uint16_t> stages;  // hechas
    FosVars vars;
    size_t flagsAt = 0, stagesAt = 0, varsAt = 0, goalsAt = 0, end = 0;
};
bool readFosQuest(const FosFile& f, const FosForm& x, FosQuest& out);

// El jugador: su NPC_ (nombre, sexo, cara, S.P.E.C.I.A.L.) y su ACHR (valores, inventario, ventajas, notas)
struct FosPlayer {
    static constexpr int kValues = 73, kSkills = 14;
    bool hasBase = false, hasSpecial = false, hasSkills = false, hasRace = false, hasFace = false, hasValues = false,
         hasItems = false, hasLists = false;
    int female = -1, level = 0;
    float karma = 0;
    uint8_t special[7] = {}, skills[kSkills] = {}, offsets[kSkills] = {};
    std::string name;
    uint32_t cls = 0, race = 0, hair = 0, eyes = 0, hairColor = 0;
    std::vector<uint32_t> headParts;
    float face[130] = {};         // 50 de geometría, 30 asimétricas y 50 de textura
    float temp[kValues] = {}, perm[kValues] = {}, damage[kValues] = {}, healthDamage = 0;
    float scale = 1;
    std::vector<FosItem> items;
    std::vector<std::pair<uint32_t, int>> perks;
    std::vector<uint32_t> notes;
    std::vector<int> tags;
    FosExtras extra;
    FosBody at;
    size_t valuesAt = 0, notesAt = 0, perksAt = 0, logAt = 0, goalsAt = 0;  // las listas de su cola
    bool hasLog = false;
};
using FosTypeOf = std::function<uint32_t(uint32_t form)>;  // tipo de registro de un formID (0: no existe)
bool readFosPlayer(const FosFile& f, const FosTypeOf& type, FosPlayer& out);

}  // namespace f3
