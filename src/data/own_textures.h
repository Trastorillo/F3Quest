// Las texturas que el jugador tenga sueltas en su carpeta Data/Textures, como en PC, en vez de las del juego. El port no trae,
// no reparte ni baja ninguna: solo lee las que haya. Se piden por su ruta y salen ya recortadas al tamaño que cabe en las gafas.
#pragma once
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace f3 {

class OwnTextures {
public:
    static constexpr int kMost = 1024, kRelief = 512;          // lado mayor de los colores y de los relieves
    static constexpr int kBare = 512;                          // sin comprimir, que ocupa cuatro veces más
    static constexpr size_t kRoom = size_t(256) << 20;         // lo que pueden ocupar las de un sitio, a su tamaño
    static constexpr size_t kTight = size_t(384) << 20;        // y hasta aquí, a la mitad. Más allá, a la cuarta parte
    // El lado que se les deja con used ya en la gráfica
    static int side(size_t used) { return used < kRoom ? kMost : used < kTight ? kMost / 2 : kMost / 4; }

    // names: rutas desde Data/Textures, con cualquier barra y mayúsculas. open: la de ese número, abierta; se cierra aquí. De
    // cualquier hilo, varias a la vez
    void set(const std::vector<std::string>& names, std::function<std::FILE*(int)> open);
    size_t count() const { return index_.size(); }
    bool has(const std::string& normalized) const { return index_.count(normalized) > 0; }
    // Como el DDS del archivo, sin los niveles que pasan de ese lado: no se llegan a leer. false: no está o no se entiende, y
    // vale la del juego
    bool read(const std::string& normalized, std::vector<uint8_t>& out, int side = kMost) const;
    size_t served() const { return served_; }
    size_t failed() const { return failed_; }

private:
    std::unordered_map<std::string, int> index_;
    std::function<std::FILE*(int)> open_;
    mutable std::atomic<size_t> served_{0}, failed_{0};
};

// En PC: las de una carpeta, con sus subcarpetas
bool openOwnTextures(OwnTextures& own, const std::string& folder);

}  // namespace f3
