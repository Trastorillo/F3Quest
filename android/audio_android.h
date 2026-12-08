// Sonido en las Quest: salida con AAudio y el mundo sonoro (src/audio). main.cpp solo llama a estas
// funciones, todas desde el hilo principal.
#pragma once
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace f3 {
class EsmFile;
}

namespace f3a {

struct LooseFiles {
    std::function<FILE*(const std::string& path)> open;                    // ruta relativa a Data, con '\'
    std::function<std::vector<std::string>(const std::string& dir)> list;  // nombres de una carpeta de Data
};

// Abre la salida de audio y los BSA de sonido (descriptores ya abiertos; -1 si falta). Si no hay
// "Fallout - Sound.bsa", el juego sigue sin sonido.
bool start(const std::vector<int>& bsaFds, LooseFiles loose);
void shutdown();
void pause(bool paused);  // la app pasa a segundo plano o vuelve

void enterCell(std::shared_ptr<const f3::EsmFile> esm, const std::string& cellEditorId);
void leaveCell();
// Exterior: celda (formID del CELL) donde está el jugador; se llama cada fotograma y solo hace algo al cambiar
void enterExteriorCell(std::shared_ptr<const f3::EsmFile> esm, uint32_t cellFormId);
// Oyente en el mundo del juego (unidades, Z arriba): posición de la cabeza y sus ejes.
void listener(const float pos[3], const float forward[3], const float up[3]);
void update(float dt);
void door(uint32_t doorBaseId, const float pos[3], bool opening);
// Un sonido (SOUN) de un guion: en pos, o sin posición si pos es nullptr
void playSound(uint32_t sounFormId, const float* pos);
// Una voz de diálogo (ver SoundWorld::playVoice); devuelve su duración en segundos, 0 si no hay
float playVoice(const std::string& path, const std::string& suffix, const float* pos);

}  // namespace f3a
