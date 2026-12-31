#include "log.h"
#include "audio_android.h"
#include "world/game_options.h"

#include <aaudio/AAudio.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <map>
#include <functional>
#include <cstring>
#include <mutex>
#include <thread>

#include "audio/mixer.h"
#include "world/whale.h"
#include "audio/soundscape.h"
#include "data/bsa.h"
#include "data/esm.h"
#include "net/voice.h"

#define ALOGI(...) F3LOG(ANDROID_LOG_INFO, __VA_ARGS__)
#define ALOGE(...) F3LOG(ANDROID_LOG_ERROR, __VA_ARGS__)

namespace f3a {
namespace {

struct State : std::enable_shared_from_this<State> {
    std::unique_ptr<f3::audio::Mixer> mixer;
    std::map<std::string, int> voices;  // una frase puede seguir sonando aunque haya empezado otra
    std::shared_ptr<f3::audio::SoundFiles> files = std::make_shared<f3::audio::SoundFiles>();
    std::unique_ptr<f3::audio::SoundWorld> world;
    std::mutex streamMu;
    AAudioStream* stream = nullptr;
    int rate = 48000;
    bool paused = false;
    std::atomic<bool> restarting{false};
    std::atomic<uint32_t> blocks{0};  // las veces que la salida ha pedido sonido
    uint32_t seenBlocks = 0;          // vigilancia, en el hilo del juego
    float still = 0, report = 0;
    std::shared_ptr<f3net::VoicePlayer> talker[f3::audio::Mixer::kLive];
};
std::shared_ptr<State> g;

aaudio_data_callback_result_t onData(AAudioStream*, void* user, void* audioData, int32_t frames) {
    auto* s = static_cast<State*>(user);
    s->mixer->render(static_cast<float*>(audioData), size_t(frames));
    ++s->blocks;
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

bool openStream(State& s);
void reopen(State* s);

void onError(AAudioStream*, void* user, aaudio_result_t error) {
    // P. ej. al cambiar de salida (auriculares). No se puede cerrar aquí: se reabre desde otro hilo.
    ALOGE("audio: error %s, se reabre la salida", AAudio_convertResultToText(error));
    reopen(static_cast<State*>(user));
}

void reopen(State* s) {
    if (s->restarting.exchange(true)) return;
    std::thread([s = s->shared_from_this()]() {
        {
            std::lock_guard<std::mutex> lk(s->streamMu);
            if (s->stream) {
                AAudioStream_requestStop(s->stream);
                AAudioStream_close(s->stream);
                s->stream = nullptr;
            }
            if (!s->paused) openStream(*s);
        }
        s->restarting = false;
    }).detach();
}

// Con streamMu tomado
bool openStream(State& s) {
    AAudioStreamBuilder* b = nullptr;
    if (AAudio_createStreamBuilder(&b) != AAUDIO_OK) return false;
    AAudioStreamBuilder_setDirection(b, AAUDIO_DIRECTION_OUTPUT);
    AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_FLOAT);
    AAudioStreamBuilder_setChannelCount(b, 2);
    AAudioStreamBuilder_setSampleRate(b, s.rate);
    AAudioStreamBuilder_setPerformanceMode(b, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    AAudioStreamBuilder_setSharingMode(b, AAUDIO_SHARING_MODE_SHARED);
    AAudioStreamBuilder_setUsage(b, AAUDIO_USAGE_GAME);
    AAudioStreamBuilder_setContentType(b, AAUDIO_CONTENT_TYPE_MUSIC);
    AAudioStreamBuilder_setDataCallback(b, onData, &s);
    AAudioStreamBuilder_setErrorCallback(b, onError, &s);
    aaudio_result_t r = AAudioStreamBuilder_openStream(b, &s.stream);
    AAudioStreamBuilder_delete(b);
    if (r != AAUDIO_OK) {
        ALOGE("audio: no se pudo abrir la salida: %s", AAudio_convertResultToText(r));
        s.stream = nullptr;
        return false;
    }
    int got = AAudioStream_getSampleRate(s.stream);
    if (got != s.rate) ALOGI("audio: la salida va a %d Hz (pedido %d)", got, s.rate);
    // Dos ráfagas de margen: poca latencia sin cortes
    AAudioStream_setBufferSizeInFrames(s.stream, AAudioStream_getFramesPerBurst(s.stream) * 2);
    r = AAudioStream_requestStart(s.stream);
    if (r != AAUDIO_OK) {
        ALOGE("audio: no arranca: %s", AAudio_convertResultToText(r));
        AAudioStream_close(s.stream);
        s.stream = nullptr;
        return false;
    }
    ALOGI("audio: salida abierta, %d Hz, ráfaga de %d tramos", got, AAudioStream_getFramesPerBurst(s.stream));
    return true;
}

// El micrófono. Abrirlo puede tardar: en otro hilo, que es el único que lo tiene mientras busy
struct MicInput {
    AAudioStream* stream = nullptr;
    int rate = 0;
    std::atomic<bool> busy{false};
    bool failed = false;
    double retryAt = 0;
};
const std::shared_ptr<MicInput> m = std::make_shared<MicInput>();

double micClock() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

AAudioStream* openMic() {
    AAudioStreamBuilder* b = nullptr;
    if (AAudio_createStreamBuilder(&b) != AAUDIO_OK) return nullptr;
    AAudioStreamBuilder_setDirection(b, AAUDIO_DIRECTION_INPUT);
    AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_I16);
    AAudioStreamBuilder_setChannelCount(b, 1);
    AAudioStreamBuilder_setSharingMode(b, AAUDIO_SHARING_MODE_SHARED);
    // El de hablar: las gafas quitan el eco de sus altavoces y el ruido
    AAudioStreamBuilder_setInputPreset(b, AAUDIO_INPUT_PRESET_VOICE_COMMUNICATION);
    AAudioStreamBuilder_setBufferCapacityInFrames(b, 48000 / 4);  // un cuarto de segundo, por si el juego se para un momento
    AAudioStream* s = nullptr;
    aaudio_result_t r = AAudioStreamBuilder_openStream(b, &s);
    AAudioStreamBuilder_delete(b);
    if (r == AAUDIO_OK) r = AAudioStream_requestStart(s);
    if (r == AAUDIO_OK && (AAudioStream_getFormat(s) != AAUDIO_FORMAT_PCM_I16 || AAudioStream_getChannelCount(s) != 1)) r = AAUDIO_ERROR_INVALID_FORMAT;
    if (r == AAUDIO_OK) return s;
    ALOGE("voz: no se pudo abrir el micrófono: %s", AAudio_convertResultToText(r));
    if (s) AAudioStream_close(s);
    return nullptr;
}

void closeMic() {
    if (m->busy || !m->stream) return;
    m->busy = true;
    std::thread([m = m] {
        AAudioStream_requestStop(m->stream);
        AAudioStream_close(m->stream);
        m->stream = nullptr;
        ALOGI("voz: micrófono cerrado");
        m->busy = false;
    }).detach();
}

}  // namespace

Mic mic(bool want) {
    if (m->busy) return Mic::kOpening;
    if (!want) {
        m->failed = false, m->retryAt = 0;
        closeMic();
        return Mic::kOff;
    }
    if (m->stream) return Mic::kOn;
    if (micClock() < m->retryAt) return m->failed ? Mic::kFailed : Mic::kOpening;
    m->busy = true;
    std::thread([m = m] {
        m->stream = openMic();
        m->failed = !m->stream;
        m->retryAt = micClock() + 5;
        if (m->stream) m->rate = AAudioStream_getSampleRate(m->stream), ALOGI("voz: micrófono abierto, %d Hz", m->rate);
        m->busy = false;
    }).detach();
    return Mic::kOpening;
}

size_t micRead(int16_t* out, size_t most, int& rate) {
    if (m->busy || !m->stream) return 0;
    rate = m->rate;
    const aaudio_result_t n = AAudioStream_read(m->stream, out, int32_t(most), 0);
    if (n >= 0) return size_t(n);
    ALOGE("voz: %s, se reabre el micrófono", AAudio_convertResultToText(n));
    m->retryAt = micClock() + 1;
    closeMic();
    return 0;
}

void talker(int seat, const std::shared_ptr<f3net::VoicePlayer>& player, const float* pos, float gain) {
    if (!g || !g->mixer) return;
    if (g->talker[seat] != player) {
        g->talker[seat] = player;
        g->mixer->setLive(seat, player ? [player](int16_t* o, size_t n) { player->pull(o, n); } : std::function<void(int16_t*, size_t)>(), f3net::kVoiceRate);
    }
    if (player) g->mixer->setLivePlace(seat, pos, gain);
}

bool start(const std::vector<int>& bsaFds, LooseFiles loose) {
    // Android puede volver a abrir la actividad sin reiniciar el proceso.
    // Cada entrada usa los archivos recién abiertos y su propio mezclador.
    if (g) shutdown();
    g = std::make_shared<State>();
    for (int fd : bsaFds) {
        if (fd < 0) continue;
        FILE* f = fdopen(fd, "rb");
        auto a = std::make_unique<f3::BsaArchive>();
        std::string err;
        if (!f || !a->open(f, &err)) {
            ALOGE("audio: BSA de sonido no válido: %s", err.c_str());
            continue;
        }
        g->files->addArchive(std::move(a));
    }
    g->files->openLoose = std::move(loose.open);
    g->files->listLoose = std::move(loose.list);
    ALOGI("audio: %zu BSA de sonido", g->files->archiveCount());

    // La frecuencia real de la salida decide la del mezclador
    std::lock_guard<std::mutex> lk(g->streamMu);
    g->mixer = std::make_unique<f3::audio::Mixer>(g->rate);
    g->world = std::make_unique<f3::audio::SoundWorld>(*g->mixer, g->files);
    if (!openStream(*g)) return false;
    int real = AAudioStream_getSampleRate(g->stream);
    if (real > 0 && real != g->rate) {
        AAudioStream_requestStop(g->stream);
        AAudioStream_close(g->stream);
        g->stream = nullptr;
        g->rate = real;
        g->world.reset();
        g->mixer = std::make_unique<f3::audio::Mixer>(g->rate);
        g->world = std::make_unique<f3::audio::SoundWorld>(*g->mixer, g->files);
        openStream(*g);
    }
    return g->stream != nullptr;
}

static void clearSessionAudio();

void shutdown() {
    mic(false);
    if (!g) return;
    {
        std::lock_guard<std::mutex> lk(g->streamMu);
        g->paused = true;
        if (g->stream) {
            AAudioStream_requestStop(g->stream);
            AAudioStream_close(g->stream);
            g->stream = nullptr;
        }
    }
    clearSessionAudio();
    g->files->openLoose = {};
    g->files->listLoose = {};
    g->world.reset();
    g.reset();
    ALOGI("audio: sesión cerrada");
}

void pause(bool paused) {
    if (paused) mic(false);  // con las gafas quitadas no se escucha
    if (!g) return;
    std::lock_guard<std::mutex> lk(g->streamMu);
    if (g->paused == paused) return;
    g->paused = paused;
    if (!g->stream) {
        if (!paused) openStream(*g);
        return;
    }
    if (paused) AAudioStream_requestPause(g->stream);
    else if (const aaudio_result_t r = AAudioStream_requestStart(g->stream); r != AAUDIO_OK) {
        // La salida se ha perdido mientras estaba en pausa
        ALOGE("audio: no sigue tras la pausa: %s, se reabre la salida", AAudio_convertResultToText(r));
        AAudioStream_close(g->stream);
        g->stream = nullptr;
        openStream(*g);
    }
}

void enterCell(std::shared_ptr<const f3::EsmFile> esm, const std::string& cellEditorId) {
    if (g && g->files->archiveCount() && esm) g->world->enterCell(std::move(esm), cellEditorId);
    if (g) g->mixer->fadeEffects(1.0f, 0.5f);  // lo que haya apagado un FadeSFX vuelve en otra celda
}

void enterExteriorCell(std::shared_ptr<const f3::EsmFile> esm, uint32_t cellFormId) {
    if (g && g->files->archiveCount() && esm && cellFormId) g->world->enterExteriorCell(std::move(esm), cellFormId);
}

void volumes(const f3::GameOptions& o) {
    if (!g) return;
    using G = f3::GameOptions;
    ALOGI("audio: volúmenes, general %.2f, música %.2f, pasos %.2f, voces %.2f, efectos %.2f, radio %.2f", o.volumeGain(G::kMaster),
          o.volumeGain(G::kMusic), o.volumeGain(G::kFoot), o.volumeGain(G::kVoice), o.volumeGain(G::kEffects), o.volumeGain(G::kRadio));
    g->mixer->setMasterGain(o.volumeGain(G::kMaster));
    g->mixer->setBusGain(f3::audio::kBusMusic, o.volumeGain(G::kMusic));
    g->mixer->setBusGain(f3::audio::kBusFoot, o.volumeGain(G::kFoot));
    g->mixer->setBusGain(f3::audio::kBusVoice, o.volumeGain(G::kVoice));
    g->mixer->setBusGain(f3::audio::kBusEffects, o.volumeGain(G::kEffects));
    g->mixer->setBusGain(f3::audio::kBusRadio, o.volumeGain(G::kRadio));
}

void leaveCell() {
    if (g) g->world->leaveCell();
}

void listener(const float pos[3], const float forward[3], const float up[3]) {
    if (g) g->mixer->setListener(pos, forward, up);
}

static void startReadyVoices();
static void startRadioIfReady();

// Si la salida deja de pedir sonido (o no se pudo reabrir), se abre otra vez, y otra cada 2 s hasta que suene.
// Cada minuto, al registro: lo que sale y con qué volúmenes
static void watch(float dt) {
    State& s = *g;
    const uint32_t blocks = s.blocks;
    s.still = blocks != s.seenBlocks || s.paused || s.restarting ? 0 : s.still + std::min(dt, 0.1f);
    s.seenBlocks = blocks;
    if (s.still > 2) {
        s.still = 0;
        ALOGE("audio: la salida lleva 2 s parada, se reabre");
        reopen(&s);
    }
    if ((s.report += dt) < 60) return;
    s.report = 0;
    ALOGI("audio: pico %.3f en el último minuto, %zu voces, efectos al %.0f %%", s.mixer->takePeak(), s.mixer->activeVoices(),
          s.mixer->effectsLevel() * 100);
}

void update(float dt) {
    if (!g) return;
    watch(dt);
    g->world->update(dt);
    startReadyVoices();
    startRadioIfReady();
}

// ---------------------------------------------------------------- pasos

namespace {
struct Walk {
    float dist = 0, air = 0;
    bool left = false;
    uint32_t frame = 0;  // la última vez que se le vio andar
};
struct Steps {
    Walk player;
    std::map<uint32_t, Walk> npcs;                                             // por referencia
    uint32_t frame = 0;
    std::map<std::string, std::vector<std::string>> folders;                   // carpeta -> ficheros
    std::map<std::string, std::shared_ptr<const f3::audio::Pcm>> pcms;         // fichero -> sonido
} steps;

// Un fichero al azar de sound\fx\fst\<material>\<parte>\ (o de conc_solid si ese material no la tiene)
std::shared_ptr<const f3::audio::Pcm> stepSound(const std::string& material, const std::string& part) {
    for (const std::string& m : {material, std::string("conc_solid")}) {
        const std::string dir = "sound\\fx\\fst\\" + m + "\\" + part;  // el índice va sin la barra final
        auto it = steps.folders.find(dir);
        if (it == steps.folders.end()) it = steps.folders.emplace(dir, g->files->listArchived(dir)).first;
        if (it->second.empty()) continue;
        const std::string& f = it->second[size_t(std::rand()) % it->second.size()];
        auto pit = steps.pcms.find(f);
        if (pit != steps.pcms.end()) return pit->second;
        std::vector<uint8_t> bytes;
        auto pcm = std::make_shared<f3::audio::Pcm>();
        std::string err;
        // Los pasos son WAV cortos (unos pocos KB): decodificarlos aquí cuesta poco, y se guardan
        if (!g->files->readArchived(f, bytes) || !f3::audio::decode(bytes.data(), bytes.size(), *pcm, &err)) pcm = nullptr;
        steps.pcms[f] = pcm;
        return pcm;
    }
    return nullptr;
}

void playStep(const float feet[3], const std::shared_ptr<const f3::audio::Pcm>& pcm, float gain) {
    if (!pcm) return;
    f3::audio::VoiceParams p;
    p.positional = true;
    std::memcpy(p.pos, feet, sizeof(p.pos));
    p.minDist = 60;
    p.maxDist = 1500;
    p.bus = f3::audio::kBusFoot;
    p.gain = gain;
    p.pitch = 0.94f + float(std::rand() % 120) / 1000.0f;  // que no suenen todos iguales
    g->mixer->play(pcm, p);
}
}  // namespace

void walkSteps(Walk& st, const float feet[3], float dt, float speed, bool onGround, bool sneaking, bool run,
               float runBlend, const char* material, float gain) {
    if (!onGround) {
        st.air += dt;
        return;
    }
    if (st.air > 0.35f) {  // vuelve al suelo después de un salto o una caída
        playStep(feet, stepSound(material, "land"), 0.8f * gain);
        st.dist = 0;
    }
    st.air = 0;
    if (speed < 20) {
        st.dist = std::min(st.dist, 40.0f);  // al echar a andar, el primer paso enseguida
        return;
    }
    // Una zancada: lo que avanza media vuelta de la animación del juego (f3info body), para que suene con el pie
    // (a media carrera, lo de en medio, como en posePlayerBody)
    const float walkStride = sneaking ? 46.0f : 51.0f, runStride = sneaking ? 66.0f : 141.0f;
    const float stride = walkStride + (runStride - walkStride) * runBlend;
    st.dist += speed * dt;
    if (st.dist < stride) return;
    st.dist -= stride;
    st.left = !st.left;
    const std::string part = std::string(sneaking ? "sneak" : run ? "run" : "walk") + (st.left ? "\\left" : "\\right");
    playStep(feet, stepSound(material, part), (sneaking ? 0.35f : 0.6f) * gain);
}

void footsteps(const float feet[3], float dt, float speed, bool onGround, bool sneaking, bool running, float runBlend,
               const char* material) {
    if (!g || !g->files->archiveCount() || !material) return;
    ++steps.frame;
    walkSteps(steps.player, feet, dt, speed, onGround, sneaking, running, runBlend, material, 1.0f);
    // Los que llevan un rato sin andar se olvidan (el primer paso al volver a andar sale enseguida)
    for (auto it = steps.npcs.begin(); it != steps.npcs.end();)
        it = steps.frame - it->second.frame > 30 ? steps.npcs.erase(it) : std::next(it);
}

void npcFootsteps(uint32_t ref, const float feet[3], float dt, float speed, const char* material) {
    if (!g || !g->files->archiveCount() || !material) return;
    Walk& st = steps.npcs[ref];
    st.frame = steps.frame;
    walkSteps(st, feet, dt, speed, true, false, speed > 200, speed > 200 ? 1.0f : 0.0f, material, 0.8f);
}

void underwater(bool on) {
    if (g) g->mixer->setUnderwater(on);
}

void fadeEffects(bool out, float seconds) {
    if (g) g->mixer->fadeEffects(out ? 0.0f : 1.0f, seconds);
}

void videoSound(std::unique_ptr<f3::audio::Stream> s) {
    if (!g) return;
    if (s) g->mixer->playMusic(std::move(s), 1.0f, 0.1f);
    else g->mixer->stopMusic(0.3f);
}

namespace {
// La pista del título se lee entera (unos MB) y se repite al acabar
class LoopStream : public f3::audio::Stream {
public:
    explicit LoopStream(std::shared_ptr<const std::vector<uint8_t>> b) : bytes_(std::move(b)) { s_ = f3::audio::openStream(*bytes_); }
    bool ok() const { return s_ != nullptr; }
    int rate() const override { return s_->rate(); }
    int channels() const override { return s_->channels(); }
    size_t read(int16_t* out, size_t frames) override {
        size_t got = s_->read(out, frames);
        if (got < frames) {
            s_ = f3::audio::openStream(*bytes_);
            if (s_) got += s_->read(out + got * size_t(channels()), frames - got);
        }
        return got;
    }

private:
    std::shared_ptr<const std::vector<uint8_t>> bytes_;
    std::unique_ptr<f3::audio::Stream> s_;
};
}  // namespace

void titleMusic(bool on) {
    if (!g) return;
    static int playing = 0;
    if (!on) {
        // Solo la del título: puede que ya suene la del sitio al que se ha llegado, o un vídeo
        if (playing) g->mixer->stopMusic(1.0f, playing);
        playing = 0;
        return;
    }
    FILE* f = g->files->openLoose ? g->files->openLoose("Music\\Special\\MainTitle.mp3") : nullptr;
    if (!f) {
        ALOGI("audio: no está Music\\Special\\MainTitle.mp3 (el título va sin música)");
        return;
    }
    auto bytes = std::make_shared<std::vector<uint8_t>>();
    uint8_t buf[1 << 16];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) bytes->insert(bytes->end(), buf, buf + n);
    fclose(f);
    auto s = std::make_unique<LoopStream>(bytes);
    if (s->ok()) playing = g->mixer->playMusic(std::move(s), 0.8f, 1.0f);
}

void sky(float hour, uint32_t weatherClass, uint32_t weatherLoopSound) {
    if (!g || !g->files->archiveCount()) return;
    g->world->setSky(hour, weatherClass);
    g->world->setWeatherLoop(weatherLoopSound);
}

void door(uint32_t doorBaseId, const float pos[3], bool opening) {
    if (g) g->world->playDoor(doorBaseId, pos, opening);
}

void sound(uint32_t sounFormId, const float* pos) {
    if (!g || !g->files->archiveCount()) return;
    if (pos && !(std::isfinite(pos[0]) && std::isfinite(pos[1]) && std::isfinite(pos[2]))) {
        ALOGE("audio: el sonido %08x viene de ningún sitio", sounFormId);
        return;
    }
    g->world->playSound(sounFormId, pos);
}

void engine(const f3::EsmFile& esm, const char* edid, const float pos[3], float level, int& voice, float& gain) {
    if (!g || !g->mixer || !g->files->archiveCount()) return;
    if (voice && !g->mixer->playing(voice)) voice = 0;
    if (level <= 0) {
        if (voice) g->mixer->stop(voice, 0.3f), voice = 0;
        return;
    }
    if (!voice) {
        const f3::Record* r = esm.byEditorId(edid);
        if (!r || !(voice = g->world->startLoop(esm, r->formId, pos, gain))) return;
    }
    g->mixer->setPosition(voice, pos), g->mixer->setGain(voice, gain * level);
}

void whale(const float pos[3]) {
    if (!g || !g->mixer) return;
    f3::audio::VoiceParams p;
    p.positional = true, p.gain = 0.55f, p.minDist = 60000, p.maxDist = 260000;  // está a un kilómetro
    for (int i = 0; i < 3; ++i) p.pos[i] = pos[i];
    g->mixer->play(f3::whaleSong(), p);
}

void menuSound(const f3::EsmFile& esm, const std::string& edid) {
    if (!g || !g->files->archiveCount()) return;
    if (const f3::Record* r = esm.byEditorId(edid)) g->world->playSound(esm, r->formId, nullptr);
}

void scriptMusic(std::shared_ptr<const f3::EsmFile> esm, uint32_t muscFormId) {
    if (g && esm) g->world->setScriptMusic(*esm, muscFormId);
}

// Bytes del fichero de una voz (el primero de la carpeta que acaba en suffix). Vacío si no está.
static std::shared_ptr<std::vector<uint8_t>> voiceBytes(const std::string& folder, const std::string& suffix,
                                                        std::string& file) {
    if (!g || !g->files->archiveCount() || folder.empty()) return nullptr;
    for (const std::string& f : g->files->listArchived(folder))
        if (f.size() >= suffix.size() && f.compare(f.size() - suffix.size(), std::string::npos, suffix) == 0) {
            file = f;
            break;
        }
    auto bytes = std::make_shared<std::vector<uint8_t>>();
    if (file.empty() || !g->files->readArchived(file, *bytes)) {
        ALOGI("voz: no está %s (...%s)", folder.c_str(), suffix.c_str());
        return nullptr;
    }
    return bytes;
}

// Voces que se decodifican en otro hilo. Decodificar una frase entera en el hilo del juego costaba 15-30 ms en
// las gafas (los tirones al hablar). Ahora la duración sale de la cabecera, la voz se decodifica aparte y
// update() la pone a sonar en cuanto está (un fotograma o dos después). El hilo no toca el mezclador: este se
// puede volver a crear al reanudar la app.
namespace {
struct PendingVoice {
    f3::audio::Pcm pcm;
    f3::audio::VoiceParams params;
    std::function<void(std::shared_ptr<const f3::audio::Pcm>)> ready;  // al empezar a sonar (labios)
    std::atomic<int> state{0};  // 0 decodificando, 1 lista, 2 no se puede
    std::string suffix;
};
void playVoice(const std::string& suffix, const std::shared_ptr<const f3::audio::Pcm>& pcm,
               const f3::audio::VoiceParams& params) {
    for (auto it = g->voices.begin(); it != g->voices.end();)
        if (!g->mixer->playing(it->second)) it = g->voices.erase(it);
        else ++it;
    int id = g->mixer->play(pcm, params);
    float ear[3];
    g->mixer->listenerPosition(ear);
    const float dist = std::hypot(params.pos[0] - ear[0], params.pos[1] - ear[1], params.pos[2] - ear[2]);
    if (dist >= params.maxDist) ALOGI("voz: %s empieza a %.0f m del jugador: no se oye", suffix.c_str(), dist / 70.0f);
    if (id) g->voices[suffix] = id;
    else ALOGE("voz: el mezclador rechazó %s (%zu canales activos)", suffix.c_str(), g->mixer->activeVoices());
}
std::vector<std::shared_ptr<PendingVoice>> pendingVoices;  // solo desde el hilo del juego
std::shared_ptr<const f3::audio::Pcm> lastVoicePcm;  // la última que empezó a sonar
}  // namespace

static void startReadyVoices() {
    for (size_t i = 0; i < pendingVoices.size();) {
        auto& v = pendingVoices[i];
        if (v->state == 0) { ++i; continue; }
        if (v->state == 1) {
            std::shared_ptr<const f3::audio::Pcm> pcm(v, &v->pcm);
            playVoice(v->suffix, pcm, v->params);
            lastVoicePcm = pcm;
            if (v->ready) v->ready(pcm);
        }
        pendingVoices.erase(pendingVoices.begin() + std::ptrdiff_t(i));
    }
}

static void decodeApart(std::shared_ptr<std::vector<uint8_t>> bytes, std::shared_ptr<PendingVoice> v, std::string file) {
    std::thread([bytes, v, file]() {
        std::string err;
        bool ok = f3::audio::decode(bytes->data(), bytes->size(), v->pcm, &err);
        if (!ok) ALOGE("voz: %s no se decodifica: %s", file.c_str(), err.c_str());
        v->state = ok ? 1 : 2;
    }).detach();
}

static std::shared_ptr<f3::audio::Pcm> readVoice(const std::string& folder, const std::string& suffix) {
    if (!g || !g->files->archiveCount() || folder.empty()) return nullptr;
    std::string file;
    for (const std::string& f : g->files->listArchived(folder))
        if (f.size() >= suffix.size() && f.compare(f.size() - suffix.size(), std::string::npos, suffix) == 0) {
            file = f;
            break;
        }
    std::vector<uint8_t> bytes;
    if (file.empty() || !g->files->readArchived(file, bytes)) {
        ALOGI("voz: no está %s (...%s)", folder.c_str(), suffix.c_str());
        return nullptr;
    }
    auto pcm = std::make_shared<f3::audio::Pcm>();
    std::string err;
    if (!f3::audio::decode(bytes.data(), bytes.size(), *pcm, &err)) {
        ALOGE("voz: %s no se decodifica: %s", file.c_str(), err.c_str());
        return nullptr;
    }
    return pcm;
}

std::shared_ptr<const f3::audio::Pcm> lastVoice() { return lastVoicePcm; }

float voice(const std::string& folder, const std::string& suffix, const float pos[3],
            std::function<void(std::shared_ptr<const f3::audio::Pcm>)> ready) {
    std::string file;
    auto bytes = voiceBytes(folder, suffix, file);
    if (!bytes) return -1;
    double secs = f3::audio::soundSeconds(bytes->data(), bytes->size());
    auto v = std::make_shared<PendingVoice>();
    f3::audio::VoiceParams& p = v->params;
    v->ready = std::move(ready);
    v->suffix = suffix;
    p.dialogue = true;
    p.bus = f3::audio::kBusVoice;
    p.positional = true;
    std::memcpy(p.pos, pos, sizeof(p.pos));
    p.pos[2] += 110;  // la boca, no los pies
    p.minDist = 250;   // se oye bien en toda la sala
    p.maxDist = 4000;
    p.gain = 1.4f;
    if (secs <= 0) {
        // Sin duración en la cabecera: como antes, entera aquí
        std::string err;
        if (!f3::audio::decode(bytes->data(), bytes->size(), v->pcm, &err)) {
            ALOGE("voz: %s no se decodifica: %s", file.c_str(), err.c_str());
            return -1;
        }
        std::shared_ptr<const f3::audio::Pcm> pcm(v, &v->pcm);
        playVoice(suffix, pcm, p);
        lastVoicePcm = pcm;
        if (v->ready) v->ready(pcm);
        return float(v->pcm.seconds());
    }
    pendingVoices.push_back(v);
    decodeApart(bytes, v, file);
    return float(secs);
}

void stopVoice(const std::string& suffix) {
    for (size_t i = 0; i < pendingVoices.size();)
        if (pendingVoices[i]->suffix == suffix) pendingVoices.erase(pendingVoices.begin() + std::ptrdiff_t(i));
        else ++i;
    if (!g) return;
    if (auto it = g->voices.find(suffix); it != g->voices.end()) {
        g->mixer->stop(it->second, 0.03f);
        g->voices.erase(it);
    }
}

// ------------------------------------------------------------------ radio

namespace {
struct Song {
    f3::audio::Pcm pcm;
    std::atomic<int> state{0};  // 0 decodificando, 1 lista, 2 no se puede
};
std::shared_ptr<Song> radioNext;
int radioId = 0;
constexpr float kRadioGain = 0.55f;
// Radio del mundo (no la del Pip-Boy): suena desde ese punto
bool radioPlaced = false;
float radioAt[3] = {0, 0, 0};

f3::audio::VoiceParams radioParams() {
    f3::audio::VoiceParams p;
    p.gain = kRadioGain;
    p.bus = f3::audio::kBusRadio;
    if (radioPlaced) {
        p.positional = true;
        std::memcpy(p.pos, radioAt, sizeof(p.pos));
        p.minDist = 100;
        p.maxDist = 1500;
        p.gain = 0.8f;
    }
    return p;
}
}  // namespace

// Los decodificadores solo conservan sus propios búferes. Al soltar estas
// referencias no pueden arrancar una voz o canción después de volver al título.
static void clearSessionAudio() {
    pendingVoices.clear();
    lastVoicePcm.reset();
    radioNext.reset();
    radioId = 0;
    radioPlaced = false;
    steps = Steps{};
}

void radioSpeaker(const float* pos) {
    radioPlaced = pos != nullptr;
    if (!pos) return;
    std::memcpy(radioAt, pos, sizeof(radioAt));
    if (g && radioId) g->mixer->setPosition(radioId, radioAt);
}

float radioVoice(const std::string& folder, const std::string& suffix) {
    radioStop();
    {
        // Como las voces: duración de la cabecera y decodificación aparte (la pone a sonar update o radioBusy)
        std::string file;
        auto bytes = voiceBytes(folder, suffix, file);
        if (!bytes) return -1;
        double secs = f3::audio::soundSeconds(bytes->data(), bytes->size());
        if (secs > 0) {
            auto song = std::make_shared<Song>();
            radioNext = song;
            std::thread([song, bytes]() {
                std::string err;
                song->state = f3::audio::decode(bytes->data(), bytes->size(), song->pcm, &err) ? 1 : 2;
            }).detach();
            return float(secs);
        }
    }
    auto pcm = readVoice(folder, suffix);
    if (!pcm) return -1;
    radioId = g->mixer->play(pcm, radioParams());
    return float(pcm->seconds());
}

bool radioSong(const f3::EsmFile& esm, uint32_t soun) {
    radioStop();
    f3::audio::SoundDef d;
    if (!g) return false;
    if (!f3::audio::readSoundDef(esm, soun, d)) {
        ALOGE("audio: radio, el sonido %08X no se lee", soun);
        return false;
    }
    std::string file = d.file;
    if (d.isDir) {
        const std::vector<std::string> all = g->files->listArchived(file);
        if (all.empty()) {
            ALOGE("audio: radio, no hay nada en %s", file.c_str());
            return false;
        }
        file = all[size_t(rand()) % all.size()];
    }
    auto bytes = std::make_shared<std::vector<uint8_t>>();
    if (!g->files->readArchived(file, *bytes)) {
        FILE* f = g->files->openLoose ? g->files->openLoose(file) : nullptr;
        if (!f) {
            ALOGE("audio: radio, no está %s", file.c_str());
            return false;
        }
        uint8_t buf[65536];
        while (size_t n = std::fread(buf, 1, sizeof(buf), f)) bytes->insert(bytes->end(), buf, buf + n);
        std::fclose(f);
    }
    auto song = std::make_shared<Song>();
    radioNext = song;
    std::thread([song, bytes, file]() {
        std::string err;
        const bool ok = f3::audio::decode(bytes->data(), bytes->size(), song->pcm, &err);
        if (ok) ALOGI("audio: radio, canción %s, %.0f s", file.c_str(), song->pcm.seconds());
        else ALOGE("audio: radio, %s: %s", file.c_str(), err.c_str());
        song->state = ok ? 1 : 2;
    }).detach();
    return true;
}

// La canción o voz de la radio que se estaba decodificando, a sonar en cuanto está
static void startRadioIfReady() {
    if (!g || !radioNext || radioNext->state == 0) return;
    if (radioNext->state == 1)
        radioId = g->mixer->play(std::shared_ptr<const f3::audio::Pcm>(radioNext, &radioNext->pcm), radioParams());
    radioNext = nullptr;
}

bool radioBusy() {
    if (!g) return false;
    if (radioNext && radioNext->state == 0) return true;
    startRadioIfReady();
    return radioId && g->mixer->playing(radioId);
}

void radioStop() {
    radioNext = nullptr;
    if (g && radioId) g->mixer->stop(radioId, 0.2f);
    radioId = 0;
}

}  // namespace f3a
