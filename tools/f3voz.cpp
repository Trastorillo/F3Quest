// El chat de voz con el amigo, sin gafas ni micrófono:
//   red voz prueba <Data> [salida.wav]   la compresión, una red que pierde y tarda, de dónde suena, y dos jugadores hablando
#include "coop_friends.h"

#include <cmath>
#include <filesystem>

#include "audio/mixer.h"
#include "net/voice.h"

namespace {

constexpr double kPi2 = 6.283185307179586;

// Algo parecido a hablar: un tono con sus armónicos que sube y baja, en sílabas. quiet: solo el ruido de la habitación
struct Speech {
    int rate;
    double t = 0, phase = 0;
    std::mt19937 rng{3};
    int16_t next(bool talk) {
        t += 1.0 / rate;
        const double f = 130 + 30 * std::sin(kPi2 * 0.7 * t);
        phase += f / rate;
        double v = 0;
        if (talk)
            for (int h = 1; h <= 20; ++h) v += std::sin(kPi2 * phase * h) * std::exp(-std::pow((h * f - 700) / 900, 2)) + 0.3 * std::sin(kPi2 * phase * h) * std::exp(-std::pow((h * f - 2400) / 500, 2));
        v *= 900 * (0.55 + 0.45 * std::sin(kPi2 * 4 * t));
        return int16_t(std::lround(v + std::normal_distribution<double>(0, 25)(rng)));
    }
    std::vector<int16_t> take(size_t n, bool talk) {
        std::vector<int16_t> out(n);
        for (int16_t& s : out) s = next(talk);
        return out;
    }
};

double rms(const std::vector<int16_t>& s) {
    double e = 0;
    for (int16_t v : s) e += double(v) * v;
    return s.empty() ? 0 : std::sqrt(e / double(s.size()));
}

void codec() {
    std::puts("Compresión y detector de voz");
    for (const int rate : {16000, 44100, 48000}) {
        Speech mic{rate};
        f3net::VoiceSender send;
        std::vector<f3net::VoiceFrame> all;
        size_t quietFrames = 0;
        auto pump = [&] { for (std::vector<f3net::VoiceFrame> f; !(f = send.take()).empty();) for (auto& x : f) if (all.empty() || x.seq > all.back().seq) all.push_back(x); };
        const auto say = [&](double seconds, bool talk) {
            for (int i = 0; i < int(seconds * 72); ++i) {
                const auto s = mic.take(size_t(rate / 72), talk);
                send.feed(s.data(), s.size(), rate), pump();
            }
        };
        say(2, false), quietFrames = all.size();
        say(3, true);
        const size_t talked = all.size();
        say(2, false);
        const size_t after = all.size() - talked;
        CHECK(!quietFrames, std::to_string(rate) + " Hz: callado no sale nada");
        CHECK(talked > 145 && talked < 158 && after < 25, "hablando 3 s, " + std::to_string(talked) + " tramos de 20 ms; al callar, " + std::to_string(after) + " más");
        bool row = true;
        for (size_t i = 1; i < all.size(); ++i) row = row && all[i].seq == all[i - 1].seq + 1;
        std::vector<int16_t> heard;
        for (size_t i = 60; i < 140; ++i) { const auto p = f3net::decodeVoice(all[i]); heard.insert(heard.end(), p.begin(), p.end()); }
        CHECK(row && rms(heard) > 1500 && rms(heard) < 5000, "seguidos, y a buen volumen: " + std::to_string(int(rms(heard))));
    }
    // Lo que se pierde al comprimir: el tramo se compara con el original pasado por el mismo camino
    Speech mic{16000};
    std::vector<int16_t> in = mic.take(16000 * 2, true);
    std::vector<double> ref;             // sin graves, como lo que se envía
    double low = 0, err = 0, sig = 0;
    for (int16_t v : in) low += (v - low) * 0.035f, ref.push_back(v - low);
    {
        // Codificar lo ya decodificado casi no cambia nada si el códec está bien; y contra el original, por correlación
        f3net::VoiceSender send;
        std::vector<int16_t> out;
        uint32_t last = 0;
        for (size_t i = 0; i + 320 <= in.size(); i += 320) {
            send.feed(&in[i], 320, 16000);
            for (std::vector<f3net::VoiceFrame> f; !(f = send.take()).empty();)
                for (auto& x : f) if (out.empty() || x.seq > last) { const auto p = f3net::decodeVoice(x); out.insert(out.end(), p.begin(), p.end()), last = x.seq; }
        }
        // En el último segundo la ganancia ya casi no se mueve: se ajusta por mínimos cuadrados, tramo a tramo
        const size_t off = in.size() / 320 * 320 - out.size();
        for (size_t k = 60; (k + 1) * 320 <= out.size(); ++k) {
            double xy = 0, xx = 0, yy = 0;
            for (size_t i = k * 320; i < (k + 1) * 320; ++i) { const double x = ref[i + off], y = out[i]; xy += x * y, xx += x * x, yy += y * y; }
            err += yy - xy * xy / xx, sig += yy;
        }
    }
    const double snr = 10 * std::log10(sig / std::max(1.0, err));
    CHECK(snr > 14, "lo que se oye se parece a lo que se dijo: " + std::to_string(snr).substr(0, 4) + " dB");
    f3net::Pose none;
    f3net::VoiceFrame f;
    f.seq = 7, f.first = -1234, f.step = 60, f.bits.fill(0xA5);
    auto bytes = f3net::packVoice(9, {f, f, f, f});
    const auto back = f3net::unpack(bytes.data(), bytes.size());
    CHECK(bytes.size() < f3net::kMaxPacket && back.kind == f3net::Kind::kVoice && back.voice.size() == 4 && back.voice[3].first == -1234 && back.voice[3].bits == f.bits, "el paquete va y vuelve, " + std::to_string(bytes.size()) + " bytes");
    int odd = 0;
    std::mt19937 rng(1);
    for (int i = 0; i < 20000; ++i) {  // roto de cualquier manera
        auto b = bytes;
        b.resize(rng() % (b.size() + 1));
        for (int k = 0; k < 3 && b.size() > 9; ++k) b[9 + rng() % (b.size() - 9)] = uint8_t(rng());
        const auto u = f3net::unpack(b.data(), b.size());
        for (const auto& v : u.voice) odd += v.step > 88, f3net::decodeVoice(v);
        odd += b.size() < bytes.size() && u.kind == f3net::Kind::kVoice;
    }
    CHECK(!odd && f3net::packVoice(9, {}).empty() && f3net::packVoice(9, std::vector<f3net::VoiceFrame>(5)).empty(), "roto, se tira entero");
}

void network(const std::string& wav) {
    std::puts("Una red que pierde, repite y desordena");
    for (const auto& [loss, jitter, name] : {std::tuple{0.0, 0.0, "buena"}, std::tuple{0.05, 0.03, "regular"}, std::tuple{0.12, 0.09, "mala"}}) {
        Speech mic{48000};
        f3net::VoiceSender send;
        f3net::VoicePlayer play;
        std::mt19937 rng{11};
        std::uniform_real_distribution<double> u(0, 1);
        struct Fly { double at; std::vector<f3net::VoiceFrame> f; };
        std::vector<Fly> fly;
        std::vector<int16_t> heard;
        double first = -1, said = -1, longest = 0, gap = 0;
        for (int i = 0; i < 72 * 20; ++i) {
            const double now = i / 72.0;
            const bool talk = now > 1 && now < 18;
            if (talk && said < 0) said = now;
            const auto s = mic.take(48000 / 72, talk);
            send.feed(s.data(), s.size(), 48000);
            for (std::vector<f3net::VoiceFrame> f; !(f = send.take()).empty();)
                for (int k = u(rng) < loss / 2 ? 2 : 1; k > 0; --k)
                    if (u(rng) >= loss) fly.push_back({now + 0.03 + jitter * u(rng), f});
            for (size_t k = 0; k < fly.size();) {
                if (fly[k].at > now) { ++k; continue; }
                for (const auto& f : fly[k].f) play.push(f);
                fly.erase(fly.begin() + long(k));
            }
            int16_t out[222];
            play.pull(out, 222);
            heard.insert(heard.end(), out, out + 222);
            const bool sound = play.talking();
            if (sound && first < 0) first = now;
            gap = sound || now < 1.5 || now > 18 ? 0 : gap + 1 / 72.0;
            longest = std::max(longest, gap);
        }
        const auto st = play.stats();
        CHECK(first - said < 0.25 && st.played > 700 && longest < 0.35, std::string(name) + ": empieza a oírse a los " + std::to_string(int((first - said) * 1000)) + " ms; " + std::to_string(st.played) + " tramos, " +
              std::to_string(st.guessed) + " disimulados, el silencio más largo " + std::to_string(int(longest * 1000)) + " ms");
        CHECK(!play.talking(), "y al callar, silencio");
        if (loss < 0.01) CHECK(st.guessed + st.skipped < 5, "con una buena no se pierde nada");
        if (!wav.empty() && loss > 0.1) {
            FILE* o = std::fopen(wav.c_str(), "wb");
            const uint32_t n = uint32_t(heard.size() * 2), h[] = {0x46464952, 36 + n, 0x45564157, 0x20746d66, 16, 0x10001, 16000, 32000, 0x100002, 0x61746164, n};
            if (o) std::fwrite(h, 1, sizeof h, o), std::fwrite(heard.data(), 1, n, o), std::fclose(o);
        }
    }
    // Un atasco: medio segundo de golpe no se queda como retraso para siempre
    f3net::VoicePlayer play;
    f3net::VoiceFrame f;
    for (int i = 0; i < 40; ++i) f.seq = uint32_t(i), play.push(f);
    CHECK(play.stats().skipped > 25, "lo atrasado se salta: " + std::to_string(play.stats().skipped));
    int16_t out[320];
    play.pull(out, 320);
    f.seq = 5000000, play.push(f), f.seq = 1, play.push(f);
    for (int i = 0; i < 60; ++i) play.pull(out, 320);
    f3net::VoicePlayer fresh;
    fresh.pull(out, 320);
    CHECK(!play.talking() && !fresh.talking() && rms({out, out + 320}) == 0, "números raros no lo dejan colgado; sin nadie, silencio");
}

void speakers() {
    std::puts("De dónde suena");
    using f3::audio::Mixer;
    Mixer m(48000);
    double phase = 0;
    size_t asked = 0;
    m.setLive(0, [&](int16_t* o, size_t n) { asked += n; for (size_t i = 0; i < n; ++i) phase += 440.0 / 16000, o[i] = int16_t(6000 * std::sin(kPi2 * phase)); }, 16000);
    const float at[3] = {0, 0, 0}, fwd[3] = {0, 1, 0}, up[3] = {0, 0, 1};
    m.setListener(at, fwd, up);
    auto ears = [&](const float* pos, float gain) {
        m.setLivePlace(0, pos, gain);
        std::vector<float> out(2 * 240);
        double l = 0, r = 0;
        for (int k = 0; k < 60; ++k) {
            m.render(out.data(), 240);
            if (k >= 20) for (size_t i = 0; i < 240; ++i) l += double(out[i * 2]) * out[i * 2], r += double(out[i * 2 + 1]) * out[i * 2 + 1];
        }
        return std::pair{std::sqrt(l / 9600), std::sqrt(r / 9600)};
    };
    const float right[3] = {300, 0, 0}, left[3] = {-300, 0, 0}, nan[3] = {std::nanf(""), 0, 0};
    const auto [rl, rr] = ears(right, 1);
    const auto [ll, lr] = ears(left, 1);
    const auto [cl, cr] = ears(nullptr, 1);
    const auto [nl, nr] = ears(nan, 1);
    CHECK(rr > rl * 1.5 && ll > lr * 1.5, "a la derecha, por la derecha; a la izquierda, por la izquierda");
    CHECK(std::abs(cl - cr) < 1e-6 && cl > 0.05 && std::abs(nl - cl) < 0.01, "en otro sitio, en los dos oídos");
    const float far[3] = {0, 20000, 0}, near[3] = {0, 100, 0};
    const auto [fl, fr] = ears(far, f3::voiceGain(far, at));
    const auto [ql, qr] = ears(near, f3::voiceGain(near, at));
    CHECK(fl > ql * 0.4 && fl < ql * 0.6, "de lejos se oye, más bajo");
    CHECK(std::abs(double(asked) - 60 * 6 * 80) < 40, "ni se adelanta ni se atrasa: " + std::to_string(asked) + " muestras");
    m.fadeEffects(0, 0), m.setUnderwater(true);
    CHECK(ears(nullptr, 1).first > cl * 0.9, "un fundido del juego no lo calla");
    m.setLive(0, {}, 16000);
    CHECK(ears(nullptr, 1).first < 1e-6, "sin amigo, nada");
}

std::string value(Friend& p, const std::string& line) {
    p.cs.openPauseMenu();
    std::string v = "(no está)";
    for (const MenuLine& l : p.cs.menus().screen().lines)
        if (l.text == line) v = l.value;
    p.cs.closeMenu();
    return v;
}

// La pausa sigue abierta al cambiarlo, para que se vea
void press(Friend& p, const char* line) {
    CHECK(p.pause(line) && p.cs.menus().open(), std::string("se cambia ") + line);
    p.cs.closeMenu();
}

void players(const EsmFile& esm, const QuestDb& db) {
    std::puts("Dos jugadores");
    Table t(esm, db);
    Friend &a = t.a, &b = t.b;
    struct Ears { Speech mic{48000}; bool talk = false, open = false; HelpSignal::Mic answer = HelpSignal::Mic::kOn; double due = 0; size_t heard = 0; double power = 0; } ears[2];
    const std::string file = (std::filesystem::temp_directory_path() / "f3voz_bob.txt").string();
    std::filesystem::remove(file);
    for (int i = 0; i < 2; ++i) {
        Friend& p = i ? b : a;
        Ears& e = ears[i];
        p.help.microphone = [&e](bool want) { return (e.open = want && e.answer == HelpSignal::Mic::kOn) ? HelpSignal::Mic::kOn : want ? e.answer : HelpSignal::Mic::kOff; };
        p.help.hearMic = [&e](int16_t* o, size_t n, int& rate) {
            rate = 48000;
            size_t k = 0;
            for (; k < n && e.due >= 1; ++k, --e.due) o[k] = e.mic.next(e.talk);
            return k;
        };
    }
    if (!t.start()) return;
    b.help.remember(file);
    std::vector<int16_t> pcm(800);
    t.before = [&](double) {
        for (int i = 0; i < 2; ++i) {
            ears[i].due = std::min(ears[i].due + 2400, 12000.0);
            (i ? b : a).help.friendVoice()->pull(pcm.data(), 800);
            const double r = rms(pcm);
            ears[i].power = ears[i].power * 0.8 + r * 0.2, ears[i].heard += r > 300;
        }
    };
    a.go(t.form("MegatonWorld")), t.run(0.5);
    CHECK(value(a, help_text::kVoice) == "(no está)", "sin nadie, no hay nada que encender");
    CHECK(t.offer(), "Alice pide ayuda: " + a.last() + " / " + b.last());
    CHECK(t.travel() && t.until(15, [&] { return t.away(); }) && t.until(4, [&] { return a.said(help_text::here("Bob")); }), "y Bob viaja: " + b.last());
    ears[0].talk = ears[1].talk = true;
    t.run(3);
    CHECK(value(a, help_text::kVoice) == "OFF" && value(b, help_text::kVoice) == "OFF" && !ears[0].open && !ears[1].open && !ears[0].heard && !ears[1].heard, "apagado de fábrica: los micrófonos, cerrados");
    a.told.clear(), b.told.clear();
    press(a, help_text::kVoice);
    CHECK(a.said(help_text::voiceWaiting("Bob")), a.last());
    CHECK(t.until(3, [&] { return b.said(help_text::voiceAsks("Alice")); }) && !ears[0].open && !ears[1].open && !ears[1].heard, "Bob se entera, y aún no se oye nada: " + b.last());
    CHECK(value(a, help_text::voiceOf("Bob")) == "OFF" && value(a, help_text::kMic) == "ON", "en la pausa, cómo lo tiene cada uno");
    press(b, help_text::kVoice);
    CHECK(t.until(3, [&] { return ears[0].power > 700 && ears[1].power > 700; }) && ears[0].open && ears[1].open, "con los dos, se oyen los dos");
    CHECK(a.said(help_text::voiceBoth("Bob")) && b.said(help_text::voiceBoth("Alice")), "y se les dice");
    press(a, help_text::kMic), t.run(1);
    ears[1].heard = ears[0].heard = 0, t.run(2);
    CHECK(!ears[0].open && !ears[1].heard && ears[0].heard > 20 && value(a, help_text::kMic) == "OFF", "Alice cierra su micrófono: no se la oye, y ella sí oye");
    press(a, help_text::kMic);
    CHECK(t.until(2, [&] { return ears[1].power > 700; }), "y lo abre");
    ears[0].talk = false, t.run(2);
    ears[1].heard = 0, t.run(1);
    CHECK(!ears[1].heard, "callada, silencio");
    ears[0].talk = true;
    press(b, help_text::kVoice), t.run(1);
    ears[0].heard = ears[1].heard = 0, t.run(2);
    CHECK(!ears[0].open && !ears[1].open && !ears[0].heard && !ears[1].heard && a.said(help_text::voiceOff("Bob")), "Bob lo apaga: se cierran los dos, " + a.last());
    a.told.clear();
    ears[1].answer = HelpSignal::Mic::kDenied;
    press(b, help_text::kVoice);
    CHECK(t.until(2, [&] { return b.said(help_text::kMicDenied); }) && value(b, help_text::kMic) == "NOT ALLOWED" && t.until(2, [&] { return ears[1].power > 700; }), "sin permiso para el micrófono, se lo dice, y oye igual");
    ears[1].answer = HelpSignal::Mic::kOn;
    b.pause(help_text::kBack), t.run(2);
    CHECK(!ears[0].open && !ears[1].open && value(b, help_text::kVoice) == "(no está)", "al volver a su partida se cierra todo");
    // Otra visita: se acuerdan
    b.help.remember(file);
    CHECK(t.offer() && t.travel() && t.until(15, [&] { return t.away(); }) && t.until(5, [&] { return ears[0].power > 700 && ears[1].power > 700; }), "la próxima vez con un amigo, ya está puesto");
    b.pause(help_text::kBack), t.run(1);
    std::filesystem::remove(file);
}

}  // namespace

int vozCommand(int argc, char** argv) {
    if (argc < 5) return 2;
    EsmFile esm;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, argv[4], &err) || !db.load(esm, &err)) return std::printf("%s\n", err.c_str()), 1;
    codec(), network(argc > 5 ? argv[5] : ""), speakers(), players(esm, db);
    std::printf(failures ? "%d fallos\n" : "todo bien\n", failures);
    return failures ? 1 : 0;
}
