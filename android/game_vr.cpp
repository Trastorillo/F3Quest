#include "log.h"
#include "game_vr.h"
#include "world/combat.h"


#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <ctime>
#include <deque>
#include <future>
#include <thread>

#include "audio_android.h"
#include "world/face_anim.h"
#include "data/esm.h"
#include "menu_box.h"
#include "vr_text.h"
#include "world/export_pc.h"
#include "world/game_world.h"
#include "world/help_signal.h"
#include "world/menu_buttons.h"
#include "world/menu_place.h"
#include "world/quest.h"
#include "world/text_depth.h"

#define GLOGI(...) F3LOG(ANDROID_LOG_INFO, __VA_ARGS__)
#define GLOGE(...) F3LOG(ANDROID_LOG_ERROR, __VA_ARGS__)

namespace {

// Lienzos: subtítulos (abajo), menú (al frente) y avisos (arriba)
constexpr int kSubW = 768, kSubH = 144;
constexpr int kMenuW = menubox::kW, kMenuH = menubox::kMinH;  // kMenuH: alto del teclado del nombre
constexpr int kNoteW = 640, kNoteH = 176;  // hasta 8 líneas por página
constexpr int kAimW = 640, kAimH = 34;  // nombre de lo que se mira
constexpr int kSneakW = 256, kSneakH = 34;  // agachado: [ OCULTO ] [ ATENCIÓN ] [ PELIGRO ]
const uint8_t kPaper[4] = {0, 0, 0, 170};
const uint8_t kMenuPaper[4] = {6, 28, 12, 235};
const uint8_t kInk[4] = {60, 255, 120, 255};
const uint8_t kName[4] = {255, 220, 120, 255};
const uint8_t kWhite[4] = {235, 235, 235, 255};
const uint8_t kClear[4] = {0, 0, 0, 0};

void mul(const float* a, const float* b, float* r) {  // r = a · b, en columnas
    for (int c = 0; c < 4; ++c)
        for (int rr = 0; rr < 4; ++rr) {
            float s = 0;
            for (int k = 0; k < 4; ++k) s += a[k * 4 + rr] * b[c * 4 + k];
            r[c * 4 + rr] = s;
        }
}

// Giro de la cabeza alrededor del eje Y (como yawOf de main.cpp): adelante = (-sin, 0, -cos)
float headYaw(const XrQuaternionf& q) {
    float fx = -2 * (q.x * q.z + q.w * q.y);
    float fz = -(1 - 2 * (q.x * q.x + q.y * q.y));
    return std::atan2(-fx, -fz);
}

}  // namespace

struct GameVr::Impl : public f3::GameView {
    GameVr* owner = nullptr;
    std::shared_ptr<const f3::EsmFile> esm;
    std::string cell;
    std::shared_ptr<f3::QuestDb> db;
    std::shared_ptr<std::atomic<bool>> dbReady;
    std::unique_ptr<f3::GameWorld> world;
    uint32_t cg00 = 0, cg01 = 0;
    bool failed = false;

    // Partidas guardadas
    f3::SaveStore store;
    std::vector<f3::SaveStore::Entry> saves;
    bool savesRead = false;
    float saveWait = 0;  // lo que lleva esperando el guardado pedido; -1: ya se ha avisado
    std::future<bool> writing;   // el fichero se escribe en otro hilo
    bool writingAuto = false;
    std::vector<uint8_t> startSave;
    bool outside = false;        // la partida nueva, ya fuera del Refugio
    bool starting = false;       // cargando la de inicio: la celda ya está montada
    std::string wantSave, wantLoad;
    bool saveAsked = false, loadAsked = false;
    float deathLeft = 0;
    bool exitAsked = false;      // se acabó la historia: al cerrar el último mensaje, al menú del principio

    // Avisos en cola: uno detrás de otro, y los largos por páginas de 8 líneas
    std::deque<std::pair<std::string, float>> notes;
    void notice(const std::string& t) {
        std::vector<std::string> lines = vrtext::wrap(vrtext::plain(t), kNoteW / 12 - 2);
        for (size_t i = 0; i < lines.size(); i += 8) {
            std::string page;
            for (size_t k = i; k < std::min(lines.size(), i + 8); ++k) page += (page.empty() ? "" : "\n") + lines[k];
            notes.push_back({page, std::clamp(1.5f + float(page.size()) * 0.05f, 3.0f, 10.0f)});
        }
        if (notes.size() > 6) notes.erase(notes.begin(), notes.end() - 6);  // no quedarse atrás
        if (noteLeft <= 0) nextNote();
    }
    void nextNote() {
        noteDirty = true;
        if (notes.empty()) {
            noteLeft = 0;
            return;
        }
        note = notes.front().first;
        noteLeft = notes.front().second;
        notes.pop_front();
    }
    // Guardada, a falta de la foto de lo que se ve (la hace quien pinta, en el fotograma siguiente)
    struct Held {
        std::vector<uint8_t> bytes;
        std::string name;
        bool automatic = false;
        std::chrono::steady_clock::time_point until;
    };
    std::unique_ptr<Held> held;
    void flushHeld() {
        if (!held) return;
        const auto h = std::move(held);
        put(std::move(h->bytes), h->name, h->automatic);
    }
    void waitWrite() {
        flushHeld();
        finishWrite();
    }
    void finishWrite() {
        if (!writing.valid()) return;
        const bool ok = writing.get();
        notice(!ok ? "The game could not be saved" : writingAuto ? "Autosaved" : "Game saved");
    }
    void pollWrite() {
        if (held && std::chrono::steady_clock::now() > held->until) flushHeld();
        if (writing.valid() && writing.wait_for(std::chrono::seconds(0)) == std::future_status::ready) finishWrite();
    }
    void saveTo(const std::string& name, bool automatic) { write(world->saveGame(), name, automatic); }
    void write(std::vector<uint8_t> bytes, const std::string& name, bool automatic, bool photo = true) {
        waitWrite();
        if (!photo) return put(std::move(bytes), name, automatic);
        savesRead = false;
        held = std::make_unique<Held>(Held{std::move(bytes), name, automatic, std::chrono::steady_clock::now() + std::chrono::milliseconds(1500)});
    }
    void put(std::vector<uint8_t> bytes, const std::string& name, bool automatic) {
        finishWrite();
        std::string n = name.empty() && !automatic ? store.newName() : name;
        GLOGI("partida: se guarda %s (%zu bytes)", automatic ? "sola" : n.c_str(), bytes.size());
        savesRead = false;
        writingAuto = automatic;
        writing = std::async(std::launch::async, [st = store, b = std::move(bytes), n, automatic]() {
            std::string err;
            const size_t copies = st.oldCopies().size();
            const bool ok = automatic ? st.writeAuto(b, &err) : st.write(n, b, &err);
            if (!ok) GLOGE("partida: no se guarda: %s", err.c_str());
            else GLOGI("partida: guardada%s", st.oldCopies().size() > copies ? ", con copia de la de formato anterior" : "");
            return ok;
        });
    }
    bool justLoaded = false;  // para avisar con onLoaded
    bool loadFrom(const std::string& name) {
        waitWrite();
        std::vector<uint8_t> bytes;
        std::string err;
        const bool got = store.read(name, bytes, &err);
        if (got) f3::keepPcBaseOf(store.dir(), bytes);
        if (!got || !world->loadGame(bytes, &err)) {
            GLOGE("partida: no se carga %s: %s", name.c_str(), err.c_str());
            notice("The save could not be loaded");
            return false;
        }
        GLOGI("partida: se carga %s", name.c_str());
        subLeft = 0;
        subDirty = menuDirty = true;
        justLoaded = true;
        notice("Game loaded");
        return true;
    }

    // Lo que se ve
    std::string subWho, subText, subVoice;
    float subLeft = 0;
    std::string note;
    float noteLeft = 0;
    menubox::State box;    // opción elegida, desplazamiento y página del texto
    std::map<uint32_t, int> termAt;  // por menú del ordenador, la opción que se eligió
    // Teclado del nombre (ShowNameMenu): letras en filas de 10 y una fila de teclas anchas
    bool naming = false;
    bool coding = false;   // el mismo teclado, para el código de un amigo: solo letras, y se puede cancelar
    std::string nameText;
    std::function<void(const std::string&)> nameDone;
    int keyRow = 0, keyCol = 0;
    static constexpr const char* kKeys[3] = {"ABCDEFGHIJ", "KLMNOPQRST", "UVWXYZ-' ."};
    static constexpr const char* kWide[3] = {"DELETE", "SPACE", "ACCEPT"};
    bool metaName = false;  // y para el nombre de Meta: también números
    static constexpr const char* kMetaKeys[4] = {"1234567890", "ABCDEFGHIJ", "KLMNOPQRST", "UVWXYZ-_. "};
    const char* const* keys() const { return metaName ? kMetaKeys : kKeys; }
    int keyRows() const { return metaName ? 4 : 3; }
    bool askName(const std::string& now, std::function<void(const std::string&)> done) override {
        naming = true;
        coding = metaName = false;
        nameText = now;
        nameDone = std::move(done);
        keyRow = keyCol = 0;
        buttons.select = true;
        anchor.reset();
        menuDirty = true;
        return true;
    }
    void pressKey() {
        if (coding) {
            if (keyRow < keyRows()) {
                const char c = keys()[keyRow][keyCol];
                if (metaName) {
                    if (c != ' ' && nameText.size() < f3net::kMaxMeta) nameText += c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c;
                } else if (c >= 'A' && c <= 'Z' && nameText.size() < f3net::kCodeLetters) nameText += c;
            } else if (keyCol == 0) {
                if (!nameText.empty()) nameText.pop_back();
            } else if (keyCol == 1 || (metaName ? !nameText.empty() : nameText.size() == f3net::kCodeLetters)) {
                naming = coding = false;
                auto d = std::move(nameDone);
                nameDone = nullptr;
                if (d) d(keyCol == 1 ? "" : nameText);
            }
            menuDirty = true;
            return;
        }
        if (keyRow == 3) {
            if (keyCol == 0 && !nameText.empty()) nameText.pop_back();
            else if (keyCol == 1 && !nameText.empty() && nameText.back() != ' ' && nameText.size() < 20) nameText += ' ';
            else if (keyCol == 2) {
                while (!nameText.empty() && nameText.back() == ' ') nameText.pop_back();
                if (nameText.empty()) return;  // sin nombre no se sale
                naming = false;
                auto d = std::move(nameDone);
                nameDone = nullptr;
                if (d) d(nameText);
            }
        } else if (nameText.size() < 20) {
            char c = kKeys[keyRow][keyCol];
            // Mayúscula al principio de cada palabra
            if (c >= 'A' && c <= 'Z' && !nameText.empty() && nameText.back() != ' ' && nameText.back() != '-') c = char(c - 'A' + 'a');
            nameText += c;
        }
        menuDirty = true;
    }
    // La opción elegida del menú del mundo
    void choose() {
        f3::GameWorld& w = *world;
        // En un ordenador, el menú siguiente sale donde estaba este, y al volver a uno, en la opción en la que se dejó
        const bool screen = w.menu().kind == f3::MessageBox::kTerminal;
        if (screen) termAt[w.menu().id] = box.selected;
        w.pressButton(box.selected);
        if (screen && w.menuOpen() && w.menu().kind == f3::MessageBox::kTerminal) {
            anchor.keep();
            if (const auto at = termAt.find(w.menu().id); at != termAt.end()) box.selected = std::min(at->second, int(w.menu().buttons.size()) - 1);
        } else {
            termAt.clear();
        }
        nextScreen = screen && w.visiting() && w.menuOpen();
        menuDirty = true;
    }
    f3::MenuHits keyHits;
    void drawName() {
        keyHits = {};
        menuCanvas.fill(0, 0, kMenuW, kMenuH, kMenuPaper);
        menuCanvas.fill(0, 0, kMenuW, 3, kInk);
        menuCanvas.fill(0, kMenuH - 3, kMenuW, kMenuH, kInk);
        menuCanvas.text(14, 14, metaName ? f3::help_text::kMetaTitle : coding ? f3::help_text::kCodeTitle : "YOUR NAME", kName);
        menuCanvas.fill(14, 44, kMenuW - 14, 74, kPaper);
        menuCanvas.text(22, 52, nameText + "_", kWhite);
        const int cw = (kMenuW - 28) / 10, top = 96, rh = 56;
        for (int r = 0; r < keyRows(); ++r)
            for (int c = 0; c < 10; ++c) {
                if (metaName && keys()[r][c] == ' ') continue;
                const bool sel = keyRow == r && keyCol == c;
                const int x = 14 + c * cw, y = top + r * rh;
                keyHits.add(float(x) / kMenuW, float(y) / menubox::kH, float(x + cw) / kMenuW, float(y + rh - 4) / menubox::kH, f3::MenuHit::kKey, r * 16 + c);
                if (sel) menuCanvas.fill(x + 2, y, x + cw - 2, y + rh - 8, kInk);
                const char k = keys()[r][c];
                menuCanvas.text(x + cw / 2 - 6, y + 14, k == ' ' ? std::string("_") : std::string(1, k), sel ? kMenuPaper : kInk);
            }
        const int ww = (kMenuW - 28) / 3, y = top + keyRows() * rh;
        for (int c = 0; c < 3; ++c) {
            const bool sel = keyRow == keyRows() && keyCol == c;
            const int x = 14 + c * ww;
            keyHits.add(float(x) / kMenuW, float(y) / menubox::kH, float(x + ww) / kMenuW, float(y + rh - 4) / menubox::kH, f3::MenuHit::kKey, keyRows() * 16 + c);
            if (sel) menuCanvas.fill(x + 2, y, x + ww - 2, y + rh - 8, kInk);
            const std::string t = coding && c == 1 ? "CANCEL" : kWide[c];
            menuCanvas.text(x + ww / 2 - int(t.size()) * 6, y + 14, t, sel ? kMenuPaper : kInk);
        }
        menuCanvas.text(14, kMenuH - 22, "STICK: MOVE   A OR TRIGGER: PRESS", kInk);
    }
    bool subDirty = false, menuDirty = false, noteDirty = false;
    f3::MenuButtons buttons;
    f3::MenuAnchor anchor;
    bool nextScreen = false;  // de visita, con un ordenador: ha elegido, y falta que conteste el amigo
    f3::MenuLook look;
    uint32_t aim = 0;
    std::string aimText;
    vrtext::Canvas subCanvas, menuCanvas, noteCanvas, aimCanvas, sneakCanvas;
    vrtext::Panel subPanel, menuPanel, notePanel, aimPanel, sneakPanel;
    int sneakShown = -2;   // nivel pintado en sneakPanel (-1: no va agachado)

    // Indicador de sigilo (como el del juego, encima de la mira): CombatWorld::Stealth
    void drawSneak(int level) {
        sneakCanvas.resize(kSneakW, kSneakH);
        if (level < 0) return;
        static const uint8_t kWarn[4] = {255, 200, 60, 255}, kDanger[4] = {255, 70, 50, 255};
        const char* t = level >= f3::CombatWorld::kDanger ? "[ DANGER ]" : level == f3::CombatWorld::kCaution ? "[ CAUTION ]" : level == f3::CombatWorld::kDetected ? "[ DETECTED ]" : "[ HIDDEN ]";
        const uint8_t* ink = level >= f3::CombatWorld::kDanger ? kDanger : level >= f3::CombatWorld::kDetected ? kWarn : hudInk;
        const int w = int(std::strlen(t)) * 12 + 20, x = (kSneakW - w) / 2;
        sneakCanvas.fill(x, 0, x + w, kSneakH, kPaper);
        sneakCanvas.text(x + 10, 8, t, ink);
    }
    uint8_t hudInk[4] = {26, 255, 128, 255};  // color del visor (menú Ajustes)
    bool dialogueSubs = true, generalSubs = true;
    float subtitleY = -0.84f;
    bool gl = false;
    XrPosef head{};

    // GameView
    void movePlayer(uint32_t cellId, const std::string& cellEdid, const float pos[3], float yaw) override {
        if (owner->onMovePlayer) owner->onMovePlayer(cellId, cellEdid, pos, yaw, false);
    }
    void loadCell(uint32_t cellId, const std::string& cellEdid, const float pos[3], float yaw) override {
        if (owner->onMovePlayer) owner->onMovePlayer(cellId, cellEdid, pos, yaw, !starting);
    }
    std::shared_ptr<const f3::Worldspace> worldspace(uint32_t w) override {
        return owner->worldspace ? owner->worldspace(w) : nullptr;
    }
    void placed(uint32_t ref, uint32_t, const float*, const float*) override {
        if (owner->onPlaced) owner->onPlaced(ref);
    }
    float animGroup(uint32_t ref, int group, float since) override {
        return owner->onPlayGroup ? owner->onPlayGroup(ref, group, since) : -1;
    }
    float playAnim(uint32_t ref, const std::string& a) override { return owner->onPlayAnim ? owner->onPlayAnim(ref, a) : -1; }
    void animSince(uint32_t ref, float s) override { if (owner->onAnimSince) owner->onAnimSince(ref, s); }
    float sit(uint32_t ref, f3::SitPhase phase, const f3::SeatClips& clips) override {
        return owner->onSit ? owner->onSit(ref, phase, clips) : 0;
    }
    bool roomToWalk(const float pos[3]) override { return !owner->onRoomToWalk || owner->onRoomToWalk(pos); }
    void magicShader(uint32_t ref, uint32_t efsh, bool on, float seconds) override { if (owner->onMagicShader) owner->onMagicShader(ref, efsh, on, seconds); }
    int restGroup(uint32_t base) override { return owner->onRestGroup ? owner->onRestGroup(base) : -1; }
    bool furnitureMarks(uint32_t base, std::vector<f3::FurnitureMarker>& out) override {
        return owner->onFurnitureMarks && owner->onFurnitureMarks(base, out);
    }
    bool playVideo(const std::string& file, std::function<void()> done) override {
        return owner->onPlayVideo && owner->onPlayVideo(file, std::move(done));
    }
    void imageEffect(uint32_t imad, const std::string&, bool on) override {
        if (owner->onImageEffect) owner->onImageEffect(imad, on);
    }
    void playMusic(uint32_t musc) override {
        if (owner->onMusic) owner->onMusic(musc);
    }
    void exitGame() override { exitAsked = true; }
    void openPortsPage() override {
        if (owner->onPortsPage) owner->onPortsPage();
    }
    void openCoffeePage() override {
        if (owner->onCoffeePage) owner->onCoffeePage();
    }
    void whaleSings(const float pos[3]) override { f3a::whale(pos); }
    void autosave() override {
        if (world && !store.dir().empty()) saveTo("", true);
    }
    void moveRef(uint32_t ref, const float pos[3], const float rot[3]) override {
        if (owner->onMoveRef) owner->onMoveRef(ref, pos, rot);
    }
    void enableRef(uint32_t ref, bool on) override {
        if (owner->onEnableRef) owner->onEnableRef(ref, on);
    }
    void setLook(uint32_t ref, int look, float since) override {
        if (owner->onSetLook) owner->onSetLook(ref, look, since);
    }
    void setOpenState(uint32_t ref, bool open, bool instant) override {
        if (owner->onSetOpenState) owner->onSetOpenState(ref, open, instant);
    }
    bool doorMoving(uint32_t ref) override { return owner->onDoorMoving && owner->onDoorMoving(ref); }
    void playerScale(float scale, bool toddler) override {
        if (owner->onPlayerScale) owner->onPlayerScale(scale, toddler);
    }
    void playerAge(bool child) override {
        if (owner->onPlayerAge) owner->onPlayerAge(child);
    }
    void playerSex(bool female) override {
        if (owner->onPlayerSex) owner->onPlayerSex(female);
    }
    void playerYoung(bool young) override {
        if (owner->onPlayerYoung) owner->onPlayerYoung(young);
    }
    void cellImageSpace(uint32_t cell, uint32_t imgs) override {
        if (owner->onCellImageSpace) owner->onCellImageSpace(cell, imgs);
    }
    void lodApocalypse() override {
        if (owner->onLodApocalypse) owner->onLodApocalypse();
    }
    void facesChanged() override {
        if (owner->onFacesChanged) owner->onFacesChanged();
    }
    float speak(const f3::SpeechLine& l) override {
        const uint32_t who = l.speaker;
        auto lips = [who](std::shared_ptr<const f3::audio::Pcm> pcm) {
            f3::FaceAnimator::get().speak(who, *pcm);  // labios, cuando empieza a sonar
        };
        float d = f3a::voice(l.voiceFolder, l.voiceSuffix, l.pos, lips);
        if (d < 0 && !l.baseVoiceFolder.empty())
            d = f3a::voice(l.baseVoiceFolder, l.voiceSuffix, l.pos, lips);
        const float shown = d > 0 ? d : std::max(2.0f, float(l.text.size()) * 0.07f);
        if (l.text.empty() && world && world->visiting()) return d;  // de visita, alguien lejos: no quita el subtítulo de otro
        subVoice = l.voiceSuffix;
        subWho = l.speakerName;
        subText = l.text;
        subLeft = (l.silent || (l.conversation ? dialogueSubs : generalSubs)) ? shown + 0.6f : 0;
        subDirty = true;
        F3LOG_ONLY("partida: %s: \"%s\" (%.1f s%s)", l.speakerName.c_str(), l.text.c_str(), shown, d > 0 ? "" : ", sin voz");
        return d;
    }
    void hush(const f3::SpeechLine& l) override {
        f3a::stopVoice(l.voiceSuffix);
        if (l.speaker) f3::FaceAnimator::get().stopSpeaking(l.speaker);
        if (l.voiceSuffix != subVoice) return;
        subLeft = 0;
        subDirty = true;
    }
    // Radio del Pip-Boy
    float radio(const f3::SpeechLine& l, uint32_t soun) override {
        if (soun) {
            if (l.caption) radioCaption(l, 5);
            return esm && f3a::radioSong(*esm, soun) ? 0 : 1;  // lo que dure lo dice radioBusy
        }
        float d = f3a::radioVoice(l.voiceFolder, l.voiceSuffix);
        if (d < 0 && !l.baseVoiceFolder.empty()) d = f3a::radioVoice(l.baseVoiceFolder, l.voiceSuffix);
        radioCaption(l, (d > 0 ? d : std::max(2.0f, float(l.text.size()) * 0.07f)) + 0.3f);
        return d;
    }
    void radioCaption(const f3::SpeechLine& l, float seconds) {
        if (!generalSubs || subLeft > 0 || l.text.empty()) return;  // sin tapar a los que hablan de verdad
        subVoice.clear();
        subWho = l.speakerName;
        subText = l.text;
        subLeft = seconds;
        subDirty = true;
    }
    void radioStop() override { f3a::radioStop(); }
    bool radioBusy() override { return f3a::radioBusy(); }
    void showMessage(const f3::MessageBox& m) override {
        if (m.kind == f3::MessageBox::kNotification) {
            notice(m.title.empty() ? m.text : m.text.empty() ? m.title : m.title + ": " + m.text);
            return;
        }
        box = {};
        buttons.select = true;  // hay que soltar el botón antes de elegir (no vale el que abrió el menú)
        menuDirty = true;
        anchor.reset();        // el menú aparece delante de donde se mire
        if (!nextScreen || m.kind != f3::MessageBox::kTerminal) return;
        // De visita, el menú siguiente de un ordenador llega un poco después de elegir: como los de aquí, en su sitio y su opción
        anchor.keep();
        if (const auto at = termAt.find(m.id); at != termAt.end()) box.selected = std::min(at->second, int(m.buttons.size()) - 1);
    }
    void playSound(uint32_t soun, const float* pos) override { f3a::sound(soun, pos); }
    void log(const std::string& s) override {
        if (f3::SessionLog::technical(s.c_str())) GLOGI("partida: %s", s.c_str());
        else F3LOG_ONLY("partida: %s", s.c_str());
    }

    void drawSub() {
        subCanvas.resize(kSubW, kSubH);
        if (subLeft <= 0 || subText.empty()) return;
        std::vector<std::string> lines = vrtext::wrap(vrtext::plain(subText), kSubW / 12 - 2);
        int n = std::min<int>(int(lines.size()), 5);
        int top = kSubH - 12 - n * 20 - 24;
        subCanvas.fill(0, std::max(0, top - 6), kSubW, kSubH, kPaper);
        subCanvas.text(12, top, subWho, kName);
        for (int i = 0; i < n; ++i) subCanvas.text(12, top + 24 + i * 20, lines[size_t(i)], kWhite);
    }
    void drawMenu() {
        menuCanvas.resize(kMenuW, menubox::kH);
        if (naming) {
            drawName();
            return;
        }
        if (!world || !world->menuOpen()) return;
        const f3::MessageBox& m = world->menu();
        menubox::draw(menuCanvas, m.title, m.text, m.buttons, box);
    }
    void drawNote() {
        noteCanvas.resize(kNoteW, kNoteH);
        if (noteLeft <= 0 || note.empty()) return;
        std::vector<std::string> lines;
        for (size_t a = 0, b; a <= note.size(); a = b + 1) {  // ya viene partido en líneas
            b = std::min(note.find('\n', a), note.size());
            lines.push_back(note.substr(a, b - a));
        }
        int n = std::min<int>(int(lines.size()), 8);
        noteCanvas.fill(0, 0, kNoteW, 12 + n * 20, kPaper);
        for (int i = 0; i < n; ++i) noteCanvas.text(12, 8 + i * 20, lines[size_t(i)], hudInk);
    }

    void drawAim() {
        aimCanvas.resize(kAimW, kAimH);
        if (aimText.empty()) return;
        std::string t = vrtext::plain(aimText).substr(0, size_t(kAimW / 12 - 2));
        const int w = int(t.size()) * 12 + 20, x = (kAimW - w) / 2;
        aimCanvas.fill(x, 0, x + w, kAimH, kPaper);
        aimCanvas.text(x + 10, 8, t, hudInk);
    }

    // Los carteles de este fotograma, ya colocados (placeText)
    struct Shown {
        const vrtext::Panel* panel;
        f3::TextPanel at;
        float model[16];
    };
    std::vector<Shown> shown;
    // De width × height metros, a dist metros delante del ancla y dy por encima de los ojos
    // place: con el tamaño y la distancia del menú Ajustes y, si van quietos, en su sitio
    void show(const vrtext::Panel& panel, float width, float height, float dist, float dy, bool place = true, bool menu = false) {
        shown.push_back({&panel, f3::TextPanel::upright(anchor.yaw(), width, height, dist, dy), {}});
        if (!place) return;
        shown.back().at = look.fit(shown.back().at);
        anchor.pin(shown.back().at, menu);
    }
};

GameVr::GameVr() : d(new Impl) { d->owner = this; }
GameVr::~GameVr() = default;

void GameVr::setSaveDir(const std::string& dir) { d->store = f3::SaveStore(dir); }

std::vector<std::pair<std::string, std::string>> GameVr::saveList() {
    if (!d->savesRead) {
        d->waitWrite();
        d->saves = d->store.list();
        d->savesRead = true;
    }
    std::vector<std::pair<std::string, std::string>> out;
    for (const auto& e : d->saves) {
        std::time_t t = std::time_t(e.header.when);
        std::tm tm{};
        localtime_r(&t, &tm);
        char b[48];
        std::snprintf(b, sizeof b, " LVL %d %02d/%02d %02d:%02d", e.header.level, tm.tm_mday, tm.tm_mon + 1, tm.tm_hour, tm.tm_min);
        out.push_back({e.name, (e.name.rfind("auto", 0) == 0 ? "(AUTO) " : "") + e.header.place + b});
    }
    return out;
}

std::shared_ptr<const f3::Image> GameVr::savePicture(const std::string& name) { return d->store.picture(name); }

bool GameVr::removeSave(const std::string& name) {
    d->waitWrite();
    const bool ok = d->store.remove(name);
    GLOGI("partida: %s %s", ok ? "se borra" : "no se puede borrar", name.c_str());
    if (!ok) d->notice("The save could not be deleted");
    d->savesRead = false;
    return ok;
}

bool GameVr::wantsPicture() const { return d->held != nullptr; }

void GameVr::setPicture(const f3::Image& picture) {
    if (!d->held) return;
    d->held->bytes = f3::addSavePicture(d->held->bytes, picture);
    d->flushHeld();
}

void GameVr::flushSave() { d->flushHeld(); }

const std::vector<f3::SaveStore::Entry>& GameVr::saveEntries() {
    saveList();
    return d->saves;
}

void GameVr::savesChanged() { d->savesRead = false; }

void GameVr::askSave(const std::string& name) {
    d->wantSave = name;
    d->saveAsked = true;
    d->saveWait = 0;
}

void GameVr::askLoad(const std::string& name) {
    d->wantLoad = name;
    d->loadAsked = true;
}

void GameVr::saveAlone(std::vector<uint8_t> bytes) {
    if (!d->store.dir().empty()) d->write(std::move(bytes), "", true, false);  // lo que se ve es del mundo del amigo
}

void GameVr::worldChanged() {
    d->subLeft = 0;
    d->naming = d->coding = false, d->nameDone = nullptr;  // lo que se estuviera escribiendo era de la otra
    d->subDirty = d->menuDirty = true;
    d->justLoaded = true;
}

void GameVr::playerDied() {
    if (d->deathLeft > 0) return;
    d->deathLeft = 4;
    d->notice("You have died");
}

bool GameVr::crossDoor(uint32_t ref) {
    if (!d->world || d->world->menuOpen()) return false;
    return d->world->useTeleportDoor(ref);
}

void GameVr::request(std::shared_ptr<const f3::EsmFile> esm, const std::string& cellEdid, std::vector<uint8_t> startSave, bool outside) {
    if (d->db || !esm) return;
    d->outside = outside;
    d->startSave = std::move(startSave);
    d->esm = esm;
    d->cell = cellEdid;
    d->db = std::make_shared<f3::QuestDb>();
    d->dbReady = std::make_shared<std::atomic<bool>>(false);
    auto db = d->db;
    auto ready = d->dbReady;
    std::thread([esm, db, ready]() {
        std::string err;
        if (!db->load(*esm, &err)) GLOGE("partida: no se leen las misiones: %s", err.c_str());
        else GLOGI("partida: %zu misiones, %zu temas, %zu INFO", db->quests.size(), db->topics.size(), db->infos.size());
        *ready = true;
    }).detach();
}

bool GameVr::requested() const { return d->db != nullptr; }

void GameVr::notify(const std::string& text) { d->notice(text); }

bool GameVr::menuOpen() const { return d->world && (d->world->menuOpen() || typing()); }
bool GameVr::typing() const { return d->naming && d->coding; }

void GameVr::askCode(std::function<void(const std::string&)> done) {
    if (!d->world || d->naming) return;
    // El mundo se para, como con la pausa
    d->world->holdMenu([&](std::function<void()> closed) {
        return d->askName("", [closed, done = std::move(done)](const std::string& code) { closed(), done(code); }) && (d->coding = true);
    });
}

void GameVr::askMeta(const std::string& now, std::function<void(const std::string&)> done) {
    if (!d->world || d->naming) return;
    d->world->holdMenu([&](std::function<void()> closed) {
        return d->askName(now, [closed, done = std::move(done)](const std::string& name) { closed(), done(name); }) && (d->coding = d->metaName = true);
    });
}

void GameVr::standUp() {
    if (d->world) d->world->standUp();
}

bool GameVr::movementLocked() const {
    // Hasta salir del Refugio: ahí los guiones siempre los devuelven (f3info partida). Fuera aún no está comprobado,
    // y quedarse clavado es peor que poder andar durante una escena.
    return d->world && !d->world->controlsEnabled() && d->world->inCharGen();
}

bool GameVr::failed() const { return d->failed; }

bool GameVr::active() const { return d->world != nullptr; }

bool GameVr::activate(uint32_t ref) {
    if (!d->world || d->world->menuOpen()) return false;
    // De visita, puertas, ordenadores, objetos, contenedores, muertos y tiendas
    if (d->world->visiting() ? !d->world->visitUsable(ref) : !d->world->activationEnabled()) return false;
    bool handled = d->world->activate(ref);
    GLOGI("partida: activa %08X%s", ref, handled ? "" : " (nada)");
    return handled;
}

// La referencia más centrada en la mirada (±29°), a menos de ~1,6 m
static uint32_t mostCentered(f3::GameWorld& w, const std::vector<uint32_t>& all, const float eye[3], float yaw,
                             const std::function<bool(uint32_t)>* can) {
    const float fx = -std::sin(yaw), fy = std::cos(yaw);
    uint32_t best = 0;
    float bestCos = std::cos(0.5f);
    for (uint32_t id : all) {
        float p[3];
        if (!w.refPos(id, p)) continue;
        float vx = p[0] - eye[0], vy = p[1] - eye[1], vz = p[2] - eye[2];
        float dist = std::sqrt(vx * vx + vy * vy);
        if (dist > 110.0f || vz < -80.0f || vz > 150.0f) continue;
        float cosA = dist < 1.0f ? 1.0f : (vx * fx + vy * fy) / dist;
        if (cosA > bestCos && (!can || (*can)(id))) {
            bestCos = cosA;
            best = id;
        }
    }
    return best;
}

uint32_t GameVr::aimedUsable(const float eye[3], float yaw, const float eyes[3], const float dir[3]) {
    if (d->world && d->world->visiting()) return d->world->pickUsable(mostCentered(*d->world, d->world->visitUsables(), eye, yaw, nullptr), eyes, dir);
    if (!d->world || !d->world->activationEnabled()) return 0;
    std::vector<uint32_t> all = d->world->usables();
    // Los personajes: se les habla
    for (uint32_t id : d->world->actorsInPlayerCell())
        if (d->world->enabled(id) && !d->world->isCreature(id) && !d->world->hostile(id, f3::kHookPlayerRef) && !d->world->combatHooks().isDead(id)) all.push_back(id);
    return d->world->pickUsable(mostCentered(*d->world, all, eye, yaw, nullptr), eyes, dir);
}

uint32_t GameVr::usableAhead(const float eye[3], const float dir[3]) {
    return d->world && (d->world->visiting() || d->world->activationEnabled()) ? d->world->usableAhead(eye, dir) : 0;
}

uint32_t GameVr::aimedGrab(const float eye[3], float yaw, const std::function<bool(uint32_t)>& can) {
    return d->world && d->world->activationEnabled() ? mostCentered(*d->world, d->world->grabCandidates(), eye, yaw, &can) : 0;
}

bool GameVr::readNote(const std::string& figure, const std::string& title, const std::string& text) {
    if (!d->world || d->world->menuOpen()) return false;
    if (d->world->ask(text, {"OK"}, [w = d->world.get(), figure](int) { w->foundOrigami(figure); }, title)) return true;
    d->notice(title + "\n" + text);  // en mitad de una conversación, sin caja
    d->world->foundOrigami(figure);
    return true;
}

bool GameVr::tellBox(const std::string& title, const std::string& text) {
    return d->world && !d->world->menuOpen() && d->world->ask(text, {"OK"}, [](int) {}, title);
}

void GameVr::setAim(uint32_t ref, bool grab, const std::string& own) {
    Impl& s = *d;
    const bool hands = s.world && s.world->freeHands;
    const std::string use = hands ? "Pinch: " : "A: ";
    std::string t = !own.empty() && s.world && !s.world->menuOpen() ? use + own : ref && s.world && !s.world->menuOpen() ? grab ? (hands ? "Close hand: " : "Right grip: ") + s.world->grabText(ref) : use + s.world->useText(ref) : std::string();
    if (ref == s.aim && t == s.aimText) return;
    s.aim = ref;
    s.aimText = t;
    if (!s.gl) return;
    s.drawAim();
    s.aimPanel.upload(s.aimCanvas);
}

void GameVr::setMenus(const f3::MenuLook& look) { d->look = look; }
void GameVr::recentered() { d->anchor.recentered(); }

bool GameVr::textPose(XrPosef& pose) const {
    if (!d->look.fixed || !d->anchor.placed()) return false;
    const float half = d->anchor.yaw() / 2, *at = d->anchor.pos();
    pose.orientation = {0, std::sin(half), 0, std::cos(half)};
    pose.position = {at[0], at[1], at[2]};
    return true;
}

void GameVr::setHud(const float rgb[3], float opacity, bool dialogueSubs, bool generalSubs, float subtitleY) {
    Impl& s = *d;
    s.dialogueSubs = dialogueSubs, s.generalSubs = generalSubs;
    s.subtitleY = subtitleY;
    s.notePanel.alpha = s.aimPanel.alpha = s.sneakPanel.alpha = opacity;
    bool same = true;
    for (int i = 0; i < 3; ++i) {
        const uint8_t v = uint8_t(rgb[i]);
        same = same && v == s.hudInk[i];
        s.hudInk[i] = v;
    }
    if (same) return;
    s.noteDirty = true;
    s.sneakShown = -2;  // se vuelven a pintar
    s.aim = 0, s.aimText.clear();
}

f3::GameWorld* GameVr::world() { return d->world.get(); }

void GameVr::initGl() {
    if (d->gl) return;
    d->subPanel.init(kSubW, kSubH);
    d->menuPanel.init(kMenuW, menubox::kH);
    d->notePanel.init(kNoteW, kNoteH);
    d->aimPanel.init(kAimW, kAimH);
    d->aimCanvas.resize(kAimW, kAimH);
    d->aimPanel.upload(d->aimCanvas);
    d->sneakPanel.init(kSneakW, kSneakH);
    d->sneakCanvas.resize(kSneakW, kSneakH);
    d->sneakPanel.upload(d->sneakCanvas);
    d->subCanvas.resize(kSubW, kSubH);
    d->menuCanvas.resize(kMenuW, menubox::kH);
    d->noteCanvas.resize(kNoteW, kNoteH);
    d->subPanel.upload(d->subCanvas);
    d->menuPanel.upload(d->menuCanvas);
    d->notePanel.upload(d->noteCanvas);
    d->gl = true;
}

void GameVr::update(float dt, bool cellReady, const float player[3], float yaw, const XrPosef& head,
                    const GameVrInput& in) {
    Impl& s = *d;
    s.head = head;
    // Las misiones ya leídas y la celda lista: empieza la partida
    if (!s.world && !s.failed && s.dbReady && *s.dbReady && cellReady) {
        s.world = std::make_unique<f3::GameWorld>(*s.esm, *s.db, s);
        if (const f3::Quest* q = s.db->questByEdid("CG00")) s.cg00 = q->formId;
        if (const f3::Quest* q = s.db->questByEdid("CG01")) s.cg01 = q->formId;
        s.world->setHooks(hooks);
        if (onWorldCreated) onWorldCreated(*s.world);
        s.world->setPlayerPos(player, yaw);
        bool loaded = false;
        if (!s.startSave.empty()) {
            std::string err;
            s.starting = true;
            loaded = s.world->loadGame(s.startSave, &err);
            s.starting = false;
            if (!loaded) GLOGE("partida: no se carga la guardada: %s", err.c_str());
            s.startSave.clear();
        }
        if (loaded) {
            GLOGI("partida: se sigue una guardada");
        } else if (s.outside && s.world->newGameOutside()) {
            GLOGI("partida: nueva partida, ya fuera del Refugio");
        } else if (!s.world->newGame(s.cell, "CG00")) {
            s.world.reset();
            s.failed = true;
        } else {
            GLOGI("partida: nueva partida en %s", s.cell.c_str());
            s.world->playVideo("Fallout INTRO Vsk.bik");  // la introducción, como al elegir Partida nueva
        }
    }
    if (!s.world) return;
    f3::GameWorld& w = *s.world;
    w.setPlayerPos(player, yaw);
    w.setPlayerLook(in.lookYaw);
    w.setPlayerSneaking(in.sneaking);
    if (s.gl) {
        auto* cw = dynamic_cast<f3::CombatWorld*>(&w.combatHooks());
        const int lv = in.sneaking ? (cw ? cw->playerDetection() : 0) : -1;
        if (lv != s.sneakShown) {
            s.sneakShown = lv;
            s.drawSneak(lv);
            s.sneakPanel.upload(s.sneakCanvas);
        }
    }
    w.cellReady(cellReady);
    bool wasOpen = w.menuOpen();
    if (dt > 0 && s.deathLeft <= 0) w.tick(std::min(dt, 0.1f));
    if (s.deathLeft > 0) {
        // El jugador ha muerto: la partida se para y al rato vuelve a la última guardada
        s.deathLeft -= dt;
        if (s.deathLeft <= 0) {
            auto all = saveList();
            if (all.empty() || !s.loadFrom(all[0].first))
                w.actorHooks().restoreAV(f3::kHookPlayerRef, 16, 1e6);
        }
    }
    s.pollWrite();
    if (s.loadAsked) {
        s.loadAsked = s.saveAsked = false;
        s.loadFrom(s.wantLoad);
    } else if (s.saveAsked && w.canSave()) {
        s.saveAsked = false;
        s.saveTo(s.wantSave, false);
    } else if (s.saveAsked && s.saveWait >= 0 && (s.saveWait += dt) > 0.5f) {
        // Hay algo a medias (una pregunta, una conversación): que se sepa que no se ha perdido
        s.saveWait = -1;
        s.notice("Your game will be saved as soon as this is finished");
    }
    if (s.justLoaded) {
        s.justLoaded = false;
        if (onLoaded) onLoaded();
    }
    // Teclado del nombre: el stick mueve por las teclas
    if (s.naming) {
        const bool up = in.stickY > 0.6f, down = in.stickY < -0.6f, left = in.stickX < -0.6f, right = in.stickX > 0.6f;
        if ((up || down) && !s.buttons.stickY) {
            const int last = s.keyRows(), cols = s.keyRow == last ? 3 : 10;
            const float at = (float(s.keyCol) + 0.5f) / float(cols);
            s.keyRow = (s.keyRow + (down ? 1 : last)) % (last + 1);
            s.keyCol = std::min(int(at * float(s.keyRow == last ? 3 : 10)), s.keyRow == last ? 2 : 9);
            s.menuDirty = true;
        }
        if ((left || right) && !s.buttons.stickX) {
            const int cols = s.keyRow == s.keyRows() ? 3 : 10;
            s.keyCol = (s.keyCol + (right ? 1 : cols - 1)) % cols;
            s.menuDirty = true;
        }
        s.buttons.stickY = up || down;
        s.buttons.stickX = left || right;
        if (in.select && !s.buttons.select) s.pressKey();
        s.buttons.select = in.select;
    } else {  // Menú: el stick mueve la selección, A o el gatillo aceptan
        const f3::MenuButtons::Press p = s.buttons.read(w, in.stickX, in.stickY, in.select);
        const int n = int(w.menu().buttons.size());
        if (p.move && n > 0) {
            s.box.selected = (s.box.selected + (p.move > 0 ? 1 : n - 1)) % n;
            s.menuDirty = true;
        }
        // Texto por páginas (si no cabe entero): stick a los lados
        if (p.page && s.box.pages > 1) {
            s.box.page = std::clamp(s.box.page + p.page, 0, s.box.pages - 1);
            s.menuDirty = true;
        }
        if (p.accept) s.choose();
    }
    if (!w.menuOpen()) s.nextScreen = false;
    if (s.exitAsked && !w.menuOpen()) {
        s.exitAsked = false;
        s.waitWrite();
        GLOGI("partida: fin de la historia");
        if (onExit) onExit();
    }
    if (wasOpen != w.menuOpen()) s.menuDirty = true;
    // Tiempos de los textos
    if (s.subLeft > 0) {
        s.subLeft -= dt;
        if (s.subLeft <= 0) s.subDirty = true;
    }
    if (s.noteLeft > 0) {
        s.noteLeft -= dt;
        if (s.noteLeft <= 0) s.nextNote();
    }
    const float at[3] = {head.position.x, head.position.y, head.position.z};
    s.anchor.update(dt, headYaw(head.orientation), at, s.naming || (w.menuOpen() && !w.menu().buttons.empty()), s.look);
    if (s.gl) {
        if (s.subDirty) { s.drawSub(); s.subPanel.upload(s.subCanvas); s.subDirty = false; }
        if (s.menuDirty) { s.drawMenu(); s.menuPanel.upload(s.menuCanvas); s.menuDirty = false; }
        if (s.noteDirty) { s.drawNote(); s.notePanel.upload(s.noteCanvas); s.noteDirty = false; }
    }
}

void GameVr::placeText(f3::TextDepth& depth, float dt, float pitch, std::vector<f3::TextPanel> all) {
    Impl& s = *d;
    s.shown.clear();
    if (s.gl && s.world) {
        const bool menu = s.world->menuOpen();
        if (s.subLeft > 0) s.show(s.subPanel, 1.1f, 1.1f * kSubH / kSubW, 1.5f, s.subtitleY);
        if (s.sneakShown >= 0 && !menu) s.show(s.sneakPanel, 0.32f, 0.32f * kSneakH / kSneakW, 1.4f, -0.13f, false);
        if (!s.aimText.empty() && !menu) {
            s.show(s.aimPanel, 0.8f, 0.8f * kAimH / kAimW, 1.4f, -0.2f, false);
            // El nombre de un personaje, encima de él (y por debajo de los avisos, si hay)
            const bool over = depth.above(s.aim, dt, pitch, s.noteLeft > 0 ? 0.17f : 10.0f, s.shown.back().at);
            float at[3];
            if (!over && s.world->refPos(s.aim, at)) depth.addPoint(at);  // un objeto pequeño no para los rayos
        }
        if (s.naming || (menu && !s.world->menu().buttons.empty())) {
            // El teclado del nombre solo usa la parte alta del lienzo: se baja para que quede centrado
            const float dy = s.naming ? -0.05f - 0.45f * float(menubox::kH - kMenuH) / kMenuW : -0.05f;
            s.show(s.menuPanel, 0.9f, 0.9f * menubox::kH / kMenuW, 1.2f, dy, true, true);
        }
        if (s.noteLeft > 0) s.show(s.notePanel, 0.9f, 0.9f * kNoteH / kNoteW, 1.5f, 0.42f);
        if (!s.look.usual())
            for (const auto& m : s.shown)
                if (m.panel == &s.menuPanel)
                    for (auto& p : s.shown)
                        if (p.panel == &s.notePanel || p.panel == &s.subPanel) f3::clearOfMenu(m.at, p.at);
    }
    for (const auto& p : s.shown) all.push_back(p.at);
    depth.update(dt, all);
    for (auto& p : s.shown) depth.model(p.at, p.model);
}

bool GameVr::pointPanel(f3::MenuPointer::Panel& p) const {
    const Impl& s = *d;
    for (const auto& m : s.shown)
        if (m.panel == &s.menuPanel) {
            if (!s.naming && s.world->hookMenuOpen()) return false;
            p.id = &s.menuPanel, p.model = m.model, p.hits = s.naming ? &s.keyHits : &s.box.hits, p.busy = s.menuDirty;
            return true;
        }
    return false;
}

void GameVr::point(const f3::MenuPointer::Out& o) {
    Impl& s = *d;
    if (!s.world || s.menuDirty) return;
    if (s.naming) {
        if (!(o.hover || o.click) || o.hit.kind != f3::MenuHit::kKey) return;
        const int r = o.hit.index / 16, c = o.hit.index % 16;
        if (r != s.keyRow || c != s.keyCol) s.keyRow = r, s.keyCol = c, s.menuDirty = true;
        if (o.click) s.pressKey();
        return;
    }
    const int n = int(s.world->menu().buttons.size());
    if (!s.world->menuOpen() || !n) return;
    if (o.settled >= 0 && o.settled < n && o.settled != s.box.selected) s.box.selected = o.settled, s.menuDirty = true;
    if (o.scroll) s.box.first = std::clamp(s.box.first + o.scroll, 0, n - 1), s.box.selected = std::clamp(s.box.selected + o.scroll, 0, n - 1), s.menuDirty = true;
    if (!o.click) return;
    if (o.hit.kind == f3::MenuHit::kPage) {
        s.box.page = std::clamp(s.box.page + o.hit.index, 0, s.box.pages - 1);
        s.menuDirty = true;
    } else if (o.hit.kind == f3::MenuHit::kRow && o.hit.index < n) {
        s.box.selected = o.hit.index;
        s.choose();
    }
}

void GameVr::draw(const float eyeVp[16]) {
    float mvp[16];
    for (const auto& p : d->shown) {
        mul(eyeVp, p.model, mvp);
        p.panel->draw(mvp);
    }
}
