// Órdenes de sonido de f3info (para probar el módulo de audio en el PC, sin las gafas):
//   f3info soundcheck <Fallout - Sound.bsa>              decodifica todos los sonidos y cuenta errores
//   f3info sound <Data> <celda o @formID exterior> [salida.wav] [segundos]  qué suena en la celda y, opcionalmente, una mezcla
//                                                         con la cabeza girando despacio en el centro de la celda
//   f3info soundpan <Data> <ruta en el BSA> <salida.wav>  un sonido dando vueltas alrededor de la cabeza
//                                                         (para comprobar el 3D con auriculares)
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "audio/decode.h"
#include "audio/mixer.h"
#include "audio/soundscape.h"
#include "data/bsa.h"
#include "data/esm.h"

using namespace f3;
using namespace f3::audio;
namespace fs = std::filesystem;

namespace {

bool writeWav(const std::string& path, const std::vector<float>& stereo, int rate) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    uint32_t dataLen = uint32_t(stereo.size() * 2);
    auto w32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
    auto w16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
    std::fwrite("RIFF", 1, 4, f);
    w32(36 + dataLen);
    std::fwrite("WAVEfmt ", 1, 8, f);
    w32(16);
    w16(1);
    w16(2);
    w32(uint32_t(rate));
    w32(uint32_t(rate) * 4);
    w16(4);
    w16(16);
    std::fwrite("data", 1, 4, f);
    w32(dataLen);
    for (float x : stereo) {
        int16_t s = int16_t(std::clamp(x, -1.0f, 1.0f) * 32767.0f);
        std::fwrite(&s, 2, 1, f);
    }
    std::fclose(f);
    return true;
}

std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

// Busca una ruta relativa ('\' como separador) sin distinguir mayúsculas, como en Windows
fs::path findCaseless(const fs::path& root, const std::string& rel) {
    fs::path cur = root;
    size_t p = 0;
    while (p <= rel.size()) {
        size_t q = rel.find('\\', p);
        std::string part = rel.substr(p, q == std::string::npos ? std::string::npos : q - p);
        p = q == std::string::npos ? rel.size() + 1 : q + 1;
        if (part.empty()) continue;
        std::error_code ec;
        bool found = false;
        for (const auto& e : fs::directory_iterator(cur, ec))
            if (lower(e.path().filename().string()) == lower(part)) {
                cur = e.path();
                found = true;
                break;
            }
        if (!found) return {};
    }
    return cur;
}

bool openSoundData(const std::string& dir, SoundFiles& files) {
    std::string err;
    for (const char* n : {"Fallout - Sound.bsa", "Fallout - Voices.bsa", "Fallout - MenuVoices.bsa"}) {
        auto a = std::make_unique<BsaArchive>();
        if (!a->open(dir + "/" + n, &err)) {
            std::fprintf(stderr, "aviso: %s: %s\n", n, err.c_str());
            continue;
        }
        files.addArchive(std::move(a));
    }
    files.openLoose = [dir](const std::string& rel) -> FILE* {
        fs::path p = findCaseless(dir, rel);
        return p.empty() ? nullptr : std::fopen(p.string().c_str(), "rb");
    };
    files.listLoose = [dir](const std::string& rel) {
        std::vector<std::string> out;
        fs::path p = findCaseless(dir, rel);
        std::error_code ec;
        if (!p.empty())
            for (const auto& e : fs::directory_iterator(p, ec))
                if (e.is_regular_file()) out.push_back(e.path().filename().string());
        return out;
    };
    return files.archiveCount() > 0;
}

// f3info mezclador x: un sitio que no es un número (ni al empezar, ni a medias, ni el del oyente) no deja mudo lo demás
int mixerCheck() {
    int bad = 0;
    auto check = [&](bool ok, const char* what) { std::printf("%s %s\n", ok ? "bien" : "MAL ", what); bad += !ok; };
    auto tone = std::make_shared<Pcm>();
    tone->rate = 48000, tone->channels = 1;
    for (int i = 0; i < 48000; ++i) tone->samples.push_back(int16_t(9000 * std::sin(i * 0.06)));
    const float nan = std::nanf(""), here[3] = {0, 100, 0}, nowhere[3] = {nan, nan, nan}, zero[3] = {0, 0, 0}, fw[3] = {0, 1, 0}, up[3] = {0, 0, 1};
    std::vector<float> out(960 * 2);
    auto heard = [&](Mixer& m) {
        m.takePeak();
        for (int i = 0; i < 20; ++i) m.render(out.data(), 960);
        for (float x : out) if (!std::isfinite(x)) return false;
        return m.takePeak() > 0.05f;
    };
    VoiceParams p;
    p.positional = p.loop = true;
    std::memcpy(p.pos, here, sizeof here);
    for (int k = 0; k < 4; ++k) {
        Mixer m(48000);
        m.setReverb(0.4f, 1.5f);
        m.setListener(zero, fw, up);
        const int id = m.play(tone, p);
        VoiceParams q = p;
        if (k == 0) std::memcpy(q.pos, nowhere, sizeof nowhere), m.play(tone, q);
        if (k == 1) m.setPosition(id, nowhere);
        if (k == 2) m.setListener(nowhere, fw, up);
        if (k == 3) {  // uno que se cuela por el volumen
            m.setGain(m.play(tone, q), nan);
            m.render(out.data(), 960);
        }
        static const char* const kWhat[] = {"un sonido que empieza en ningún sitio", "uno que se va a ningún sitio", "el oyente en ningún sitio",
                                            "un volumen que no es un número"};
        check(heard(m), kWhat[k]);
    }
    std::printf(bad ? "%d mal\n" : "todo bien\n", bad);
    return bad;
}

// f3info voztiempo <Voices.bsa> [n]: cuánto cuesta decodificar una voz entera frente a sacar solo su duración
// (lo que hace ahora f3a::voice en el hilo del juego), en las n primeras voces .ogg del archivo
int voiceTiming(const std::string& bsaPath, size_t n) {
    BsaArchive a;
    std::string err;
    if (!a.open(bsaPath, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    using clk = std::chrono::steady_clock;
    auto ms = [](clk::time_point t) { return std::chrono::duration<double, std::milli>(clk::now() - t).count(); };
    std::vector<uint8_t> buf;
    double tRead = 0, tFull = 0, tLen = 0, maxFull = 0, maxLen = 0, secs = 0, worstDiff = 0;
    size_t done = 0;
    for (const auto& e : a.entries()) {
        if (done >= n) break;
        if (e.path.size() < 4 || e.path.compare(e.path.size() - 4, 4, ".ogg") != 0) continue;
        auto t = clk::now();
        if (!a.read(e, buf, &err)) continue;
        tRead += ms(t);
        t = clk::now();
        double len = soundSeconds(buf.data(), buf.size());
        double l = ms(t);
        t = clk::now();
        Pcm pcm;
        if (!decode(buf.data(), buf.size(), pcm, &err)) continue;
        double f = ms(t);
        tLen += l;
        tFull += f;
        maxLen = std::max(maxLen, l);
        maxFull = std::max(maxFull, f);
        secs += pcm.seconds();
        worstDiff = std::max(worstDiff, std::fabs(len - pcm.seconds()));
        ++done;
    }
    if (!done) { std::puts("ninguna voz .ogg"); return 1; }
    std::printf("%zu voces (%.1f s de media): leer del BSA %.2f ms, decodificar entera %.2f ms (máx. %.1f), solo la "
                "duración %.3f ms (máx. %.2f); la duración difiere como mucho %.3f s\n", done, secs / double(done),
                tRead / double(done), tFull / double(done), maxFull, tLen / double(done), maxLen, worstDiff);
    return 0;
}

int soundcheck(const std::string& bsaPath) {
    BsaArchive a;
    std::string err;
    if (!a.open(bsaPath, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    std::map<std::string, size_t> kinds;
    size_t ok = 0, bad = 0, other = 0;
    double seconds = 0;
    std::vector<uint8_t> buf;
    for (const auto& e : a.entries()) {
        std::string ext = e.path.substr(e.path.find_last_of('.') + 1);
        if (ext != "wav" && ext != "ogg" && ext != "mp3") { ++other; continue; }
        Pcm pcm;
        if (!a.read(e, buf, &err) || !decode(buf.data(), buf.size(), pcm, &err)) {
            if (bad < 20) std::printf("  falla %s: %s\n", e.path.c_str(), err.c_str());
            ++bad;
            continue;
        }
        ++ok;
        seconds += pcm.seconds();
        char k[64];
        std::snprintf(k, sizeof(k), "%s %d Hz %s", ext.c_str(), pcm.rate, pcm.channels == 1 ? "mono" : "estéreo");
        ++kinds[k];
    }
    std::printf("%zu sonidos bien (%.0f minutos), %zu con error, %zu ficheros que no son sonido\n", ok, seconds / 60, bad,
                other);
    for (const auto& [k, n] : kinds) std::printf("  %6zu  %s\n", n, k.c_str());
    return bad ? 1 : 0;
}

// f3info pasos <Data> <material> <acústica> <salida.wav>: 8 pasos andando por ese material (carpeta de
// sound\fx\fst\) delante del oyente, con la reverberación de ese tipo de acústica (ANAM del ASPC; 0 sin ella),
// y el golpe de caer al final. Da el pico y si sale algún NaN.
int footstepDemo(const std::string& dir, const std::string& material, int environment, const std::string& outPath) {
    SoundFiles files;
    if (!openSoundData(dir, files)) { std::fprintf(stderr, "error: no hay BSA de sonido en %s\n", dir.c_str()); return 1; }
    PcmCache cache;
    Mixer mx(48000);
    float head[3] = {0, 0, 112}, fwd[3] = {0, 1, 0}, up[3] = {0, 0, 1};
    mx.setListener(head, fwd, up);
    float wet, decay;
    reverbPreset(environment, wet, decay);
    mx.setReverb(wet, decay);
    std::vector<float> out(size_t(6.0f * 48000) * 2);
    size_t played = 0;
    std::string err;
    for (int i = 0; i < 9; ++i) {
        const std::string part = i == 8 ? "land" : std::string("walk\\") + (i % 2 ? "right" : "left");
        std::vector<std::string> list = files.listArchived("sound\\fx\\fst\\" + material + "\\" + part);
        if (list.empty()) { std::printf("  sin ficheros en %s\\%s\n", material.c_str(), part.c_str()); continue; }
        auto pcm = cache.get(files, list[size_t(i) % list.size()], &err);
        if (!pcm) { std::printf("  %s: %s\n", list[0].c_str(), err.c_str()); continue; }
        VoiceParams p;
        p.positional = true;
        p.pos[0] = 20, p.pos[1] = 40, p.pos[2] = 0;
        p.minDist = 60, p.maxDist = 1500, p.gain = 0.6f;
        // Medio segundo entre pasos (andar a 2 m/s con zancadas de 1 m)
        const size_t at = size_t(i) * 24000;
        for (size_t f = played; f < at && f < out.size() / 2; f += 256)
            mx.render(&out[f * 2], std::min<size_t>(256, std::min(at, out.size() / 2) - f));
        played = std::min(at, out.size() / 2);
        mx.play(pcm, p);
    }
    for (size_t f = played; f < out.size() / 2; f += 256) mx.render(&out[f * 2], std::min<size_t>(256, out.size() / 2 - f));
    float peak = 0;
    size_t nans = 0;
    for (float v : out) {
        if (std::isnan(v)) ++nans;
        else peak = std::max(peak, std::fabs(v));
    }
    if (!writeWav(outPath, out, 48000)) { std::fprintf(stderr, "error: no se puede escribir %s\n", outPath.c_str()); return 1; }
    std::printf("%s, acústica %d (nivel %.2f, %.2f s): pico %.2f, %zu NaN -> %s\n", material.c_str(), environment, wet,
                decay, peak, nans, outPath.c_str());
    return nans ? 1 : 0;
}

int soundpan(const std::string& dir, const std::string& path, const std::string& outPath) {
    SoundFiles files;
    if (!openSoundData(dir, files)) { std::fprintf(stderr, "error: no hay BSA de sonido en %s\n", dir.c_str()); return 1; }
    PcmCache cache;
    std::string err;
    auto pcm = cache.get(files, path, &err);
    if (!pcm) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    Mixer mx(48000);
    float head[3] = {0, 0, 0}, fwd[3] = {0, 1, 0}, up[3] = {0, 0, 1};
    mx.setListener(head, fwd, up);
    VoiceParams p;
    p.loop = true;
    p.positional = true;
    p.minDist = 50;
    p.maxDist = 3000;
    int id = mx.play(pcm, p);
    const float secs = 8, radius = 150;  // ~2 m, una vuelta completa en 8 s empezando delante
    std::vector<float> out(size_t(secs * 48000) * 2);
    const size_t block = 256;
    for (size_t f = 0; f < out.size() / 2; f += block) {
        float a = float(f) / 48000.0f / secs * 6.2831853f;
        float pos[3] = {radius * std::sin(a), radius * std::cos(a), 0};  // en sentido horario visto desde arriba
        mx.setPosition(id, pos);
        mx.render(&out[f * 2], std::min(block, out.size() / 2 - f));
    }
    if (!writeWav(outPath, out, 48000)) { std::fprintf(stderr, "error: no se puede escribir %s\n", outPath.c_str()); return 1; }
    std::printf("%s: %d Hz, %d canales, %.1f s; vuelta de 8 s (delante, derecha, detrás, izquierda) en %s\n", path.c_str(),
                pcm->rate, pcm->channels, pcm->seconds(), outPath.c_str());
    return 0;
}

int sound(int argc, char** argv) {
    std::string dir = argv[2], cell = argv[3], err;
    auto esm = std::make_shared<EsmFile>();
    if (!esm->load(dir + "/Fallout3.esm", &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    SoundFiles files;
    if (!openSoundData(dir, files)) { std::fprintf(stderr, "error: no hay BSA de sonido en %s\n", dir.c_str()); return 1; }
    PcmCache cache;
    CellSounds cs;
    // Exterior: la celda por su formID con '@' delante (p. ej. @10C1, la salida del Refugio 101)
    const bool exterior = !cell.empty() && cell[0] == '@';
    const uint32_t extId = exterior ? uint32_t(std::strtoul(cell.c_str() + 1, nullptr, 16)) : 0;
    bool ok = exterior ? gatherExteriorSounds(*esm, files, cache, extId, cs) : gatherCellSounds(*esm, files, cache, cell, cs);
    if (!ok) { std::fprintf(stderr, "error: no existe la celda %s\n", cell.c_str()); return 1; }
    std::printf("celda %s\n", cell.c_str());
    if (cs.ambient)
        std::printf("  ambiente: %s (%s), %.1f s\n", cs.ambientDef.editorId.c_str(), cs.ambientDef.file.c_str(), cs.ambient->seconds());
    else
        std::printf("  ambiente: ninguno\n");
    std::printf("  música: %s %s\n", cs.musicPath.empty() ? (cs.hasMusicRecord ? "(silencio)" : exterior ? "(ninguna: se usa la de explorar por defecto)" : "(ninguna: se usa la de interiores por defecto)") : cs.musicPath.c_str(),
                cs.musicEditorId.c_str());
    std::printf("  %zu emisores:\n", cs.emitters.size());
    for (const auto& e : cs.emitters)
        if (e.around)
            std::printf("    %08X %-4s %-32s suelto, alrededor del oyente, probabilidad %.0f %%\n", e.refId, e.source.c_str(),
                        e.def.editorId.c_str(), e.chance * 100);
        else
            std::printf("    %08X %-4s %-32s %s%s%s dist %.0f-%.0f  (%.0f, %.0f, %.0f)\n", e.refId, e.source.c_str(),
                        e.def.editorId.c_str(), e.def.loop() ? "bucle" : "suelto", e.def.is2D() ? " 2D" : "",
                        e.def.hasCurve ? " curva" : "", e.def.minDist, e.def.maxDist, e.pos[0], e.pos[1], e.pos[2]);
    std::printf("  %zu tipos de puerta con sonido\n", cs.doors.size());
    for (const auto& [id, d] : cs.doors)
        std::printf("    %08X abrir %s, cerrar %s\n", id, d.open.editorId.c_str(), d.close.editorId.c_str());
    for (const auto& p : cs.problems) std::printf("  problema: %s\n", p.c_str());
    if (argc < 5) return 0;

    // Mezcla: la cabeza en el centro de los emisores, girando una vuelta entera
    float secs = argc >= 6 ? float(std::atof(argv[5])) : 20.0f;
    float c[3] = {0, 0, 0};
    size_t placed = 0;
    for (const auto& e : cs.emitters) placed += e.around ? 0 : 1;
    for (const auto& e : cs.emitters)
        if (!e.around)
            for (int i = 0; i < 3; ++i) c[i] += e.pos[i] / float(placed);
    Mixer mx(48000);
    SoundWorld world(mx, files);
    if (exterior) world.enterExteriorCell(esm, extId);
    else world.enterCell(esm, cell);
    for (int i = 0; i < 2000 && !world.current(); ++i) {
        world.update(0);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    std::vector<float> out(size_t(secs * 48000) * 2);
    const size_t block = 480;  // 10 ms, como un fotograma corto
    for (size_t f = 0; f < out.size() / 2; f += block) {
        float a = float(f) / 48000.0f / secs * 6.2831853f;
        float fwd[3] = {std::sin(a), std::cos(a), 0}, up[3] = {0, 0, 1};
        mx.setListener(c, fwd, up);
        world.update(float(block) / 48000.0f);
        std::this_thread::sleep_for(std::chrono::microseconds(200));  // deja leer la música al otro hilo
        mx.render(&out[f * 2], std::min(block, out.size() / 2 - f));
    }
    if (!writeWav(argv[4], out, 48000)) { std::fprintf(stderr, "error: no se puede escribir %s\n", argv[4]); return 1; }
    std::printf("mezcla de %.0f s en %s (cabeza en %.0f, %.0f, %.0f)\n", secs, argv[4], c[0], c[1], c[2]);
    return 0;
}

}  // namespace

// Devuelve -1 si la orden no es de sonido
int soundCommand(int argc, char** argv) {
    std::string cmd = argv[1];
    if (cmd == "mezclador") return mixerCheck();
    if (cmd == "soundcheck") return soundcheck(argv[2]);
    if (cmd == "pasos" && argc >= 6) return footstepDemo(argv[2], argv[3], std::atoi(argv[4]), argv[5]);
    if (cmd == "voztiempo") return voiceTiming(argv[2], argc > 3 ? size_t(std::atoi(argv[3])) : 300);
    if (cmd == "sound" && argc >= 4) return sound(argc, argv);
    if (cmd == "soundpan" && argc >= 5) return soundpan(argv[2], argv[3], argv[4]);
    if (cmd == "sound" || cmd == "soundpan") {
        std::puts("uso: f3info sound <Data> <celda> [salida.wav] [segundos] | soundpan <Data> <ruta> <salida.wav>");
        return 2;
    }
    return -1;
}
