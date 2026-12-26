// Partidas guardadas: formato propio (no el .fos del juego), con versión, y ficheros en una carpeta de la aplicación.
//
// Un fichero lleva:
//   "F3QS", versión (u32), CRC-32 de lo que sigue, y secciones: etiqueta (u32), versión de la sección (u32),
//   tamaño (u32) y datos. Una sección que no se conoce se salta; una que falta deja su parte como al empezar.
//     HEAD  lo que se enseña en la lista y hace falta para cargar la celda (SaveHeader)
//     QUST  misiones, variables de los guiones y globales (QuestRuntime)
//     WRLD  referencias cambiadas, diálogo, objetivos, controles, reloj (GameWorld)
//     CHAR  valores de actor, inventarios, notas, efectos (ActorHooks: CharacterSystem)
//     CMBT  muertos, peleas, salud de los personajes (CombatHooks: CombatWorld)
//     FACE  la cara del jugador y las que la copian (FaceState)
//     FOS3  en vez de las anteriores: una partida de PC tal cual, que se convierte al cargarla (import_pc.h)
// De las referencias solo se guardan las que ya no están como en el ESM. Todo son formID y números: nada del juego.
//
// Cada clase describe su estado una sola vez, en una plantilla persist(Ar&) que sirve para escribir (SaveWriter) y
// para leer (SaveReader). Están todas en savegame.cpp. Los contenedores sin orden se escriben ordenados por clave,
// para que guardar, cargar y volver a guardar dé los mismos bytes (lo comprueba "f3info partida --guardar-cada").
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace f3 {

// 2: ventajas, hechizos y lo de world_sim; 3: quién pisa cada disparador; 4: efectos en marcha, adicciones, niveles por
// repartir y radio
// 6: imagen de las celdas, mallas apagadas y el Megatón del horizonte
// 7: delitos del personaje; 8: postura de los muertos que cayeron con física
// 9: la cerradura de una puerta con destino vale para sus dos hojas
// 10: lo visto en el mapa local, el marcador del jugador y las notas leídas
// 11: las frases que cada uno dice una vez al día
constexpr uint32_t kSaveVersion = 11;

class SaveWriter {
public:
    static constexpr bool loading = false;
    uint32_t version = kSaveVersion;
    std::vector<uint8_t> out;
    void raw(void* p, size_t n) {
        const uint8_t* b = static_cast<const uint8_t*>(p);
        out.insert(out.end(), b, b + n);
    }
    bool ok() const { return true; }
};

class SaveReader {
public:
    static constexpr bool loading = true;
    uint32_t version = kSaveVersion;
    SaveReader(const uint8_t* p, size_t n) : p_(p), end_(p + n) {}
    void raw(void* p, size_t n) {
        if (bad_ || size_t(end_ - p_) < n) {
            bad_ = true;
            std::memset(p, 0, n);
            return;
        }
        std::memcpy(p, p_, n);
        p_ += n;
    }
    void fail() { bad_ = true; }
    bool ok() const { return !bad_; }
    size_t left() const { return size_t(end_ - p_); }

private:
    const uint8_t* p_;
    const uint8_t* end_;
    bool bad_ = false;
};

// Huella del estado (FNV-1a): para saber si una referencia ha cambiado desde que se leyó del ESM
class SaveHash {
public:
    static constexpr bool loading = false;
    uint32_t version = kSaveVersion;
    uint64_t h = 1469598103934665603ull;
    void raw(void* p, size_t n) {
        const uint8_t* b = static_cast<const uint8_t*>(p);
        for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
    }
    bool ok() const { return true; }
};

// io(ar, x...): escribe o lee cada valor. Números y enumerados tal cual (little-endian, como el PC y las Quest).
template <class A, class T, std::enable_if_t<std::is_arithmetic_v<T> || std::is_enum_v<T>, int> = 0>
void io1(A& a, T& v) {
    if constexpr (std::is_same_v<T, bool>) {
        uint8_t b = v ? 1 : 0;
        a.raw(&b, 1);
        if constexpr (A::loading) v = b != 0;
    } else {
        a.raw(&v, sizeof(T));
    }
}
template <class A, class T, size_t N>
void io1(A& a, T (&v)[N]) {
    for (T& x : v) io1(a, x);
}

template <class A, class T, std::enable_if_t<std::is_class_v<T>, int> = 0>
void io1(A& a, T& v);  // clases: los contenedores de abajo, o su persist(a)

namespace savedetail {
template <class A>
uint32_t count(A& a, size_t n) {
    uint32_t c = uint32_t(n);
    a.raw(&c, 4);
    return a.ok() ? c : 0;
}
template <class A, class M>
void ioMap(A& a, M& m) {
    uint32_t n = count(a, m.size());
    if constexpr (A::loading) {
        m.clear();
        for (uint32_t i = 0; i < n && a.ok(); ++i) {
            typename M::key_type k{};
            typename M::mapped_type v{};
            io1(a, k);
            io1(a, v);
            if (a.ok()) m.emplace(std::move(k), std::move(v));
        }
    } else {
        std::vector<typename M::value_type*> order;
        order.reserve(m.size());
        for (auto& kv : m) order.push_back(&kv);
        std::sort(order.begin(), order.end(), [](auto* x, auto* y) { return x->first < y->first; });
        for (auto* kv : order) {
            typename M::key_type k = kv->first;
            io1(a, k);
            io1(a, kv->second);
        }
    }
}
template <class T> struct Kind { static constexpr int v = 0; };
template <class K, class V> struct Kind<std::map<K, V>> { static constexpr int v = 1; };
template <class K, class V> struct Kind<std::unordered_map<K, V>> { static constexpr int v = 1; };
template <class K> struct Kind<std::set<K>> { static constexpr int v = 2; };
template <class T> struct Kind<std::vector<T>> { static constexpr int v = 3; };
template <> struct Kind<std::string> { static constexpr int v = 4; };
template <class X, class Y> struct Kind<std::pair<X, Y>> { static constexpr int v = 5; };
}  // namespace savedetail

template <class A, class T, std::enable_if_t<std::is_class_v<T>, int>>
void io1(A& a, T& v) {
    constexpr int kind = savedetail::Kind<T>::v;
    if constexpr (kind == 1) {
        savedetail::ioMap(a, v);
    } else if constexpr (kind == 2) {
        uint32_t n = savedetail::count(a, v.size());
        if constexpr (A::loading) {
            v.clear();
            for (uint32_t i = 0; i < n && a.ok(); ++i) {
                typename T::key_type k{};
                io1(a, k);
                if (a.ok()) v.insert(std::move(k));
            }
        } else {
            for (typename T::key_type k : v) io1(a, k);
        }
    } else if constexpr (kind == 3) {
        uint32_t n = savedetail::count(a, v.size());
        if constexpr (A::loading) {
            v.clear();
            for (uint32_t i = 0; i < n && a.ok(); ++i) {
                typename T::value_type x{};
                io1(a, x);
                if (a.ok()) v.push_back(std::move(x));
            }
        } else {
            for (auto& x : v) io1(a, x);
        }
    } else if constexpr (kind == 4) {
        uint32_t n = savedetail::count(a, v.size());
        if constexpr (A::loading) {
            if (n > a.left()) a.fail();
            v.assign(a.ok() ? n : 0, '\0');
        }
        if (!v.empty()) a.raw(v.data(), v.size());
    } else if constexpr (kind == 5) {
        io1(a, v.first);
        io1(a, v.second);
    } else {
        v.persist(a);
    }
}

template <class A, class... T>
void io(A& a, T&... v) {
    (io1(a, v), ...);
}

// ------------------------------------------------------------------ fichero

// Lo que se sabe de una partida guardada sin cargarla
struct SaveHeader {
    uint32_t esmRecords = 0;   // registros del Fallout3.esm con el que se guardó
    uint64_t when = 0;         // segundos desde 1970
    double played = 0;         // segundos de juego
    std::string place;         // dónde está el jugador (nombre de la celda o del mundo), UTF-8
    std::string quest;         // última misión con objetivos
    int level = 1;
    float hour = 0;            // reloj del juego
    uint32_t day = 0;          // días desde que empezó
    uint32_t cell = 0, world = 0;  // world: 0 si es un interior
    std::string cellEdid;
    float pos[3] = {0, 0, 0};
    float yaw = 0;
    template <class A>
    void persist(A& a) {
        io(a, esmRecords, when, played, place, quest, level, hour, day, cell, world, cellEdid, pos, yaw);
    }
};

struct SaveSection {
    uint32_t tag = 0, version = 0;
    const uint8_t* data = nullptr;
    size_t size = 0;
};

// La foto y el nombre que enseña la lista de partidas. Van en secciones aparte (PICT y NAME): las partidas de antes no los
// llevan, y una aplicación anterior se los salta
constexpr int kSavePictureW = 256, kSavePictureH = 192;
struct Image;
std::vector<uint8_t> addSavePicture(const std::vector<uint8_t>& save, const Image& picture);  // la misma partida, con la foto
bool readSavePicture(const std::vector<uint8_t>& save, Image& out);

std::vector<uint8_t> packSave(const std::vector<std::pair<uint32_t, std::vector<uint8_t>>>& sections);
// Comprueba la cabecera y el CRC y devuelve las secciones (apuntan dentro de bytes)
bool unpackSave(const std::vector<uint8_t>& bytes, std::vector<SaveSection>& out, std::string* error = nullptr);
bool readSaveHeader(const std::vector<uint8_t>& bytes, SaveHeader& out, std::string* error = nullptr);
bool savedPlaceScreensOnly(const std::vector<uint8_t>& bytes);  // GameWorld::placeScreensOnly de esa partida

// Carpeta de partidas. Cada una es <nombre>.f3q; se escribe en un fichero aparte y se cambia de nombre al acabar,
// para que un corte a medias no estropee la que había.
class SaveStore {
public:
    SaveStore() = default;
    explicit SaveStore(std::string dir) : dir_(std::move(dir)) {}
    struct Entry {
        std::string name;
        SaveHeader header;
        std::string player = {};  // cómo se llama el personaje; vacío si la partida es de antes de guardarlo
    };
    bool write(const std::string& name, const std::vector<uint8_t>& bytes, std::string* error = nullptr) const;
    bool read(const std::string& name, std::vector<uint8_t>& bytes, std::string* error = nullptr) const;
    bool remove(const std::string& name) const;
    std::shared_ptr<const Image> picture(const std::string& name) const;  // nullptr si no tiene
    // Guardado automático: "auto1" es el último; los anteriores pasan a auto2 y auto3
    bool writeAuto(const std::vector<uint8_t>& bytes, std::string* error = nullptr) const;
    // Nombre libre para una partida nueva guardada a mano ("partida7")
    std::string newName() const;
    // Copias de las partidas de otro formato (véase keepOld), con su nombre de fichero
    std::vector<std::string> oldCopies() const;
    // Todas las que se pueden leer, la más nueva primero
    std::vector<Entry> list() const;
    const std::string& dir() const { return dir_; }

private:
    // Antes de pisar una partida de otro formato (que la aplicación que la escribió ya no podría leer): deja al lado una
    // copia idéntica, <nombre>.v<formato>-<CRC>.copia. Una sola por partida: las de este formato no se copian y, si la
    // copia ya está, no se repite. Para recuperarla basta con volver a llamarla <nombre>.f3q. false: no se ha podido
    // copiar y no hay que tocar la partida.
    bool keepOld(const std::string& name, std::string* error) const;
    std::string path(const std::string& name) const { return dir_ + "/" + name + ".f3q"; }
    std::string dir_;
};

}  // namespace f3
