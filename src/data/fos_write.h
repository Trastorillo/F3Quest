// Cambiar una partida del Fallout 3 de PC (fos.h) sin tocar lo que no se entiende.
//
// Un .fos lleva mucho que solo sabe leer el juego (qué estaba haciendo cada personaje, su memoria, los efectos a medias), así que no
// se fabrica uno: se parte del que se trajo del PC y se sustituyen las formas que han cambiado, o se añaden. Lo demás queda byte
// a byte como lo escribió el juego, y sin ningún cambio sale el mismo fichero.
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "data/fos.h"

namespace f3 {

class FosPatch;

// Escribe como el juego: casi todo acaba en '|'
class FosOut {
public:
    explicit FosOut(FosPatch& p) : patch_(&p) {}
    std::vector<uint8_t> bytes;
    template <class T> FosOut& raw(T v) { const auto* p = reinterpret_cast<const uint8_t*>(&v); bytes.insert(bytes.end(), p, p + sizeof v); return *this; }
    template <class T> FosOut& put(T v) { raw(v); return bar(); }
    FosOut& bar() { bytes.push_back('|'); return *this; }
    FosOut& u8(int v) { return put(uint8_t(v)); }
    FosOut& u32(uint32_t v) { return put(v); }
    FosOut& f(float v) { return put(v); }
    FosOut& rawRef(uint32_t id);
    FosOut& ref(uint32_t id) { return rawRef(id).bar(); }
    FosOut& count(size_t n);
    FosOut& copy(const uint8_t* from, const uint8_t* to) { bytes.insert(bytes.end(), from, to); return *this; }
    FosOut& copy(const FosForm& x, size_t from, size_t to) { return copy(x.data + from, x.data + to); }

private:
    FosPatch* patch_;
};

class FosPatch {
public:
    FosPatch(const FosFile& file, const EsmFile& esm);

    // Lo que enseña la lista de partidas del PC
    int level = 1;
    std::string place;  // UTF-8
    double played = 0;
    void picture(const uint8_t* rgba, int w, int h);  // al tamaño de la que había

    std::vector<uint32_t> stats;
    std::map<uint32_t, float> globals;  // solo las que cambian
    void player(uint32_t world, uint32_t cell, const float pos[3]);

    uint32_t code(uint32_t id);     // la referencia de 3 bytes de un formID (0: nada, o de un plugin que esa partida no tiene)
    bool knows(uint32_t id) const;  // su plugin está en la partida
    uint32_t newId() { return 0xFF000000u | nextId_++; }  // para algo creado en la partida
    void set(const FosForm& x, uint32_t flags, std::vector<uint8_t> data) { changed_[x.at] = {x.id, x.type, flags, std::move(data)}; }
    void add(uint32_t id, uint8_t type, uint32_t flags, std::vector<uint8_t> data) { added_.push_back({id, type, flags, std::move(data)}); }
    size_t edits() const { return changed_.size() + added_.size(); }

    std::vector<uint8_t> build();  // vacío: no se ha podido

private:
    struct Form {
        uint32_t id = 0;
        uint8_t type = 0;
        uint32_t flags = 0;
        std::vector<uint8_t> data;
    };
    void write(std::vector<uint8_t>& out, uint32_t ref, const Form& x) const;
    const FosFile& file_;
    std::vector<int> order_;       // plugin de aquí -> el suyo (-1: no está)
    std::vector<uint32_t> ids_;    // su lista, tal cual, y lo que se le añade
    std::unordered_map<uint32_t, uint32_t> index_;
    std::map<size_t, Form> changed_;
    std::vector<Form> added_;
    std::vector<uint8_t> shot_;
    uint32_t nextId_ = 0;
    bool moved_ = false;
    uint32_t world_ = 0, cell_ = 0;
    float pos_[3] = {0, 0, 0};
};

}  // namespace f3
