#include "game_vr.h"

#include <android/log.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <thread>

#include "audio_android.h"
#include "data/esm.h"
#include "vr_text.h"
#include "world/game_world.h"
#include "world/quest.h"

#define GLOGI(...) __android_log_print(ANDROID_LOG_INFO, "F3Quest", __VA_ARGS__)
#define GLOGE(...) __android_log_print(ANDROID_LOG_ERROR, "F3Quest", __VA_ARGS__)

namespace {

// Lienzos: subtítulos (abajo), menú (al frente) y avisos (arriba)
constexpr int kSubW = 768, kSubH = 144;
constexpr int kMenuW = 640, kMenuH = 400;
constexpr int kNoteW = 640, kNoteH = 96;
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

float wrapAngle(float a) {
    while (a > 3.14159265f) a -= 6.2831853f;
    while (a < -3.14159265f) a += 6.2831853f;
    return a;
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

    // Lo que se ve
    std::string subWho, subText;
    float subLeft = 0;
    std::string note;
    float noteLeft = 0;
    int selected = 0;
    bool subDirty = false, menuDirty = false, noteDirty = false;
    bool selectLatched = true, stickLatched = false;
    float anchorYaw = 0;
    bool anchorSet = false;
    bool turning = false;
    vrtext::Canvas subCanvas, menuCanvas, noteCanvas;
    vrtext::Panel subPanel, menuPanel, notePanel;
    bool gl = false;
    XrPosef head{};

    // GameView
    void movePlayer(uint32_t, const std::string& cellEdid, const float pos[3], float yaw) override {
        if (owner->onMovePlayer) owner->onMovePlayer(cellEdid, pos, yaw);
    }
    void moveRef(uint32_t ref, const float pos[3], const float rot[3]) override {
        if (owner->onMoveRef) owner->onMoveRef(ref, pos, rot);
    }
    void enableRef(uint32_t ref, bool on) override {
        if (owner->onEnableRef) owner->onEnableRef(ref, on);
    }
    void setOpenState(uint32_t ref, bool open) override {
        if (owner->onSetOpenState) owner->onSetOpenState(ref, open);
    }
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
    void facesChanged() override {
        if (owner->onFacesChanged) owner->onFacesChanged();
    }
    float speak(const f3::SpeechLine& l) override {
        float d = f3a::voice(l.voiceFolder, l.voiceSuffix, l.pos);
        subWho = l.speakerName;
        subText = l.text;
        float shown = d > 0 ? d : std::max(2.0f, float(l.text.size()) * 0.07f);
        subLeft = shown + 0.6f;
        subDirty = true;
        GLOGI("partida: %s: \"%s\" (%.1f s%s)", l.speakerName.c_str(), l.text.c_str(), shown, d > 0 ? "" : ", sin voz");
        return d;
    }
    void showMessage(const f3::MessageBox& m) override {
        if (m.kind == f3::MessageBox::kNotification) {
            note = m.title.empty() ? m.text : m.text.empty() ? m.title : m.title + ": " + m.text;
            noteLeft = 6;
            noteDirty = true;
            return;
        }
        selected = 0;
        selectLatched = true;  // hay que soltar el botón antes de elegir (no vale el que abrió el menú)
        menuDirty = true;
        anchorSet = false;     // el menú aparece delante de donde se mire
    }
    void playSound(uint32_t soun, const float* pos) override { f3a::sound(soun, pos); }
    void log(const std::string& s) override { GLOGI("partida: %s", s.c_str()); }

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
        menuCanvas.resize(kMenuW, kMenuH);
        if (!world || !world->menuOpen()) return;
        const f3::MessageBox& m = world->menu();
        menuCanvas.fill(0, 0, kMenuW, kMenuH, kMenuPaper);
        menuCanvas.fill(0, 0, kMenuW, 3, kInk);
        menuCanvas.fill(0, kMenuH - 3, kMenuW, kMenuH, kInk);
        int y = 14;
        if (!m.title.empty()) {
            menuCanvas.text(14, y, m.title, kName);
            y += 26;
        }
        for (const std::string& l : vrtext::wrap(vrtext::plain(m.text), kMenuW / 12 - 2)) {
            if (y > kMenuH - 40 - int(m.buttons.size()) * 30) break;
            menuCanvas.text(14, y, l, kWhite);
            y += 20;
        }
        y = std::max(y + 10, kMenuH - 36 - int(m.buttons.size()) * 30);
        for (size_t i = 0; i < m.buttons.size(); ++i) {
            bool sel = int(i) == selected;
            if (sel) menuCanvas.fill(8, y - 4, kMenuW - 8, y + 20, kInk);
            menuCanvas.text(20, y, vrtext::plain(m.buttons[i]).substr(0, size_t(kMenuW / 12 - 4)), sel ? kMenuPaper : kInk);
            y += 30;
        }
        menuCanvas.text(14, kMenuH - 22, "STICK: ELEGIR   A O GATILLO: ACEPTAR", kInk);
    }
    void drawNote() {
        noteCanvas.resize(kNoteW, kNoteH);
        if (noteLeft <= 0 || note.empty()) return;
        std::vector<std::string> lines = vrtext::wrap(vrtext::plain(note), kNoteW / 12 - 2);
        int n = std::min<int>(int(lines.size()), 4);
        noteCanvas.fill(0, 0, kNoteW, 12 + n * 20, kPaper);
        for (int i = 0; i < n; ++i) noteCanvas.text(12, 8 + i * 20, lines[size_t(i)], kInk);
    }

    // Modelo de un panel de width × height metros, a dist metros delante del ancla y dy por encima de los ojos
    void panelModel(float width, float height, float dist, float dy, float out[16]) const {
        float fx = -std::sin(anchorYaw), fz = -std::cos(anchorYaw);
        float rx = -fz, rz = fx;  // derecha
        float c[3] = {head.position.x + fx * dist, head.position.y + dy, head.position.z + fz * dist};
        float m[16] = {rx * width, 0, rz * width, 0,
                       0, height, 0, 0,
                       -fx, 0, -fz, 0,
                       c[0], c[1], c[2], 1};
        std::memcpy(out, m, sizeof(m));
    }
};

GameVr::GameVr() : d(new Impl) { d->owner = this; }
GameVr::~GameVr() = default;

void GameVr::request(std::shared_ptr<const f3::EsmFile> esm, const std::string& cellEdid) {
    if (d->db || !esm) return;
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

bool GameVr::menuOpen() const { return d->world && d->world->menuOpen(); }

bool GameVr::movementLocked() const {
    // Solo en lo que ya se juega (CG00 y CG01): CG02 desactiva los controles y aún no los devuelve
    if (!d->world || d->world->controlsEnabled()) return false;
    const f3::QuestRuntime& q = d->world->quests();
    return (d->cg00 && q.running(d->cg00)) || (d->cg01 && q.running(d->cg01));
}

bool GameVr::active() const { return d->world != nullptr; }

bool GameVr::activate(uint32_t ref) {
    if (!d->world || d->world->menuOpen()) return false;
    bool handled = d->world->activate(ref);
    GLOGI("partida: activa %08X%s", ref, handled ? "" : " (nada)");
    return handled;
}

uint32_t GameVr::aimedUsable(const float eye[3], float yaw) {
    if (!d->world) return 0;
    float fx = -std::sin(yaw), fy = std::cos(yaw);
    uint32_t best = 0;
    float bestCos = std::cos(0.5f);  // ±29°
    for (uint32_t id : d->world->usables()) {
        float p[3];
        if (!d->world->refPos(id, p)) continue;
        float vx = p[0] - eye[0], vy = p[1] - eye[1], vz = p[2] - eye[2];
        float dist = std::sqrt(vx * vx + vy * vy);
        if (dist > 110.0f || vz < -80.0f || vz > 150.0f) continue;
        float cosA = dist < 1.0f ? 1.0f : (vx * fx + vy * fy) / dist;
        if (cosA > bestCos) {
            bestCos = cosA;
            best = id;
        }
    }
    return best;
}

f3::GameWorld* GameVr::world() { return d->world.get(); }

void GameVr::initGl() {
    if (d->gl) return;
    d->subPanel.init(kSubW, kSubH);
    d->menuPanel.init(kMenuW, kMenuH);
    d->notePanel.init(kNoteW, kNoteH);
    d->subCanvas.resize(kSubW, kSubH);
    d->menuCanvas.resize(kMenuW, kMenuH);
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
        if (!s.world->newGame(s.cell, "CG00")) {
            s.world.reset();
            s.failed = true;
        } else {
            GLOGI("partida: nueva partida en %s", s.cell.c_str());
        }
    }
    if (!s.world) return;
    f3::GameWorld& w = *s.world;
    w.setPlayerPos(player, yaw);
    w.cellReady(cellReady);
    bool wasOpen = w.menuOpen();
    if (dt > 0) w.tick(std::min(dt, 0.1f));
    // Menú: el stick mueve la selección, A o el gatillo aceptan
    if (w.menuOpen()) {
        int n = int(w.menu().buttons.size());
        bool up = in.stickY > 0.6f, down = in.stickY < -0.6f;
        if ((up || down) && !s.stickLatched && n > 0) {
            s.selected = (s.selected + (down ? 1 : n - 1)) % n;
            s.menuDirty = true;
        }
        s.stickLatched = up || down;
        if (in.select && !s.selectLatched) {
            w.pressButton(s.selected);
            s.menuDirty = true;
        }
    }
    s.selectLatched = in.select;
    if (wasOpen != w.menuOpen()) s.menuDirty = true;
    // Tiempos de los textos
    if (s.subLeft > 0) {
        s.subLeft -= dt;
        if (s.subLeft <= 0) s.subDirty = true;
    }
    if (s.noteLeft > 0) {
        s.noteLeft -= dt;
        if (s.noteLeft <= 0) s.noteDirty = true;
    }
    // Los paneles siguen a la cabeza con calma: solo giran si se mira a más de 35° de ellos
    float hy = headYaw(head.orientation);
    if (!s.anchorSet) {
        s.anchorYaw = hy;
        s.anchorSet = true;
    }
    float diff = wrapAngle(hy - s.anchorYaw);
    if (std::fabs(diff) > 0.6f) s.turning = true;
    if (s.turning) {
        s.anchorYaw = wrapAngle(s.anchorYaw + diff * std::min(1.0f, dt * 4.0f));
        if (std::fabs(diff) < 0.05f) s.turning = false;
    }
    if (s.gl) {
        if (s.subDirty) { s.drawSub(); s.subPanel.upload(s.subCanvas); s.subDirty = false; }
        if (s.menuDirty) { s.drawMenu(); s.menuPanel.upload(s.menuCanvas); s.menuDirty = false; }
        if (s.noteDirty) { s.drawNote(); s.notePanel.upload(s.noteCanvas); s.noteDirty = false; }
    }
}

void GameVr::draw(const float eyeVp[16]) {
    Impl& s = *d;
    if (!s.gl || !s.world) return;
    float model[16], mvp[16];
    if (s.subLeft > 0) {
        s.panelModel(1.1f, 1.1f * kSubH / kSubW, 1.5f, -0.38f, model);
        mul(eyeVp, model, mvp);
        s.subPanel.draw(mvp);
    }
    if (s.world->menuOpen()) {
        s.panelModel(0.9f, 0.9f * kMenuH / kMenuW, 1.2f, -0.05f, model);
        mul(eyeVp, model, mvp);
        s.menuPanel.draw(mvp);
    }
    if (s.noteLeft > 0) {
        s.panelModel(0.9f, 0.9f * kNoteH / kNoteW, 1.5f, 0.35f, model);
        mul(eyeVp, model, mvp);
        s.notePanel.draw(mvp);
    }
}
