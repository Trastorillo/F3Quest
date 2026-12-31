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
struct GameOptions;
namespace audio {
class Stream;
struct Pcm;
}
}

namespace f3net { class VoicePlayer; }

namespace f3a {

struct LooseFiles {
    std::function<FILE*(const std::string& path)> open;                    // ruta relativa a Data, con '\'
    std::function<std::vector<std::string>(const std::string& dir)> list;  // nombres de una carpeta de Data
};

// Abre la salida de audio y los BSA de sonido (descriptores ya abiertos; -1 si falta). Si no hay
// "Fallout - Sound.bsa", el juego sigue sin sonido.
bool start(const std::vector<int>& bsaFds, LooseFiles loose);
void shutdown();
void volumes(const f3::GameOptions& o);  // los del menú Ajustes
void pause(bool paused);  // la app pasa a segundo plano o vuelve

void enterCell(std::shared_ptr<const f3::EsmFile> esm, const std::string& cellEditorId);
void leaveCell();
// Exterior: celda (formID del CELL) donde está el jugador; se llama cada fotograma y solo hace algo al cambiar
void enterExteriorCell(std::shared_ptr<const f3::EsmFile> esm, uint32_t cellFormId);
// Oyente en el mundo del juego (unidades, Z arriba): posición de la cabeza y sus ejes.
void listener(const float pos[3], const float forward[3], const float up[3]);
void update(float dt);
// Exterior: hora del juego y clase del tiempo atmosférico (para los sonidos de región) y el bucle del WTHR
// (0: ninguno). Lo llama ExteriorView.
void sky(float hour, uint32_t weatherClass, uint32_t weatherLoopSound);
void door(uint32_t doorBaseId, const float pos[3], bool opening);
// Sonido pedido por un guion (PlaySound): SOUN del ESM, en pos o en 2D si pos es nullptr
void sound(uint32_t sounFormId, const float* pos);
// Sonido de los menús (SOUN por su EditorID): vale antes de entrar en ninguna celda
// Un ruido que sigue mientras se llame, por su EditorID. voice y gain los guarda quien lo pide (0 al empezar). level 0: se calla
void engine(const f3::EsmFile& esm, const char* edid, const float pos[3], float level, int& voice, float& gain);
void whale(const float pos[3]);  // el canto de la ballena de origami (world/whale.h), desde donde está
void menuSound(const f3::EsmFile& esm, const std::string& edid);
// PlayMusic de un guion: MUSC del ESM, hasta que se cambie de celda
void scriptMusic(std::shared_ptr<const f3::EsmFile> esm, uint32_t muscFormId);
// Voz de una frase: el fichero de la carpeta (en Fallout - Voices.bsa) que acaba en suffix, sonando en pos.
// Devuelve cuánto dura (s), o -1 si no está.
// ready: cuando empieza a sonar, con el sonido ya decodificado (para mover los labios); puede ser uno o dos
// fotogramas después, porque se decodifica en otro hilo.
float voice(const std::string& folder, const std::string& suffix, const float pos[3],
            std::function<void(std::shared_ptr<const f3::audio::Pcm>)> ready = {});
// Calla una frase por su suffix, si es la última que se pidió (parar una holocinta)
void stopVoice(const std::string& suffix);
// La última voz que ha empezado a sonar con voice()
std::shared_ptr<const f3::audio::Pcm> lastVoice();
// Radio del Pip-Boy, en los oídos: una frase (como voice) o una canción (SOUN), que se decodifica en otro hilo.
// radioBusy: sigue preparándose o sonando; hay que llamarla cada fotograma para que empiece.
float radioVoice(const std::string& folder, const std::string& suffix);
bool radioSong(const f3::EsmFile& esm, uint32_t sounFormId);
bool radioBusy();
void radioStop();
// La radio que suena sale de un objeto del mundo en pos (nullptr: la del Pip-Boy, en los oídos)
void radioSpeaker(const float* pos);
// Pasos del jugador (cada fotograma): material de lo que pisa (carpeta de sound\fx\fst\: "conc_solid",
// "dirt"...), los pies, la velocidad en horizontal (unidades/s), si pisa suelo y si va agachado. Al caer al
// suelo después de un salto o una caída, el golpe (land).
void footsteps(const float feet[3], float dt, float speed, bool onGround, bool sneaking, bool running, float runBlend,
               const char* material);
// Pasos de un personaje que anda (cada fotograma mientras anda, después de footsteps)
void npcFootsteps(uint32_t ref, const float feet[3], float dt, float speed, const char* material);
// Cabeza bajo el agua: todo suena apagado
void underwater(bool on);
// FadeSFX: los efectos a 0 (out) o de vuelta, en esos segundos
void fadeEffects(bool out, float seconds);

// Chat de voz. El micrófono (con el permiso ya dado): se llama cada fotograma con lo que se quiere, y dice cómo está. Se abre y se
// cierra en otro hilo. micRead: lo oído desde la última vez, en mono
enum class Mic { kOff, kOpening, kOn, kFailed };
Mic mic(bool want);
size_t micRead(int16_t* out, size_t most, int& rate);
// Lo que dice el amigo, desde pos (nullptr: en los dos oídos). Cada fotograma; player nullptr: nadie
void talker(int seat, const std::shared_ptr<f3net::VoicePlayer>& player, const float* pos, float gain);

// Sonido de un vídeo, por el canal de la música (nullptr: lo quita)
void videoSound(std::unique_ptr<f3::audio::Stream> s);
// Música de la pantalla de título: Music\\Special\\MainTitle.mp3 de la copia del jugador, en bucle (off: se funde)
void titleMusic(bool on);

}  // namespace f3a
