#include "world/game_options.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>

#include "world/hand_hints.h"

namespace f3 {
namespace {

constexpr int kTicks = 20;  // pasos de una barra

// Una opción: su rótulo y el valor al que apunta (solo uno de los tres)
struct Option {
    const char* label;
    std::function<bool*(GameOptions&)> flag;
    std::function<float*(GameOptions&)> bar;
    std::function<int*(GameOptions&)> list;
    std::vector<const char*> names;  // de la lista, o de no y sí
    const char* about = "";          // qué hace, debajo de la lista
    bool info = false;               // no se cambia: names[0] es su texto
};

Option flag(const char* l, bool GameOptions::* m, const char* off = "No", const char* on = "Yes") {
    return {l, [m](GameOptions& o) { return &(o.*m); }, {}, {}, {off, on}};
}
Option bar(const char* l, float GameOptions::* m) { return {l, {}, [m](GameOptions& o) { return &(o.*m); }, {}, {}}; }
Option volume(const char* l, int i) { return {l, {}, [i](GameOptions& o) { return &o.volume[i]; }, {}, {}}; }
Option list(const char* l, int GameOptions::* m, std::vector<const char*> names) {
    return {l, {}, {}, [m](GameOptions& o) { return &(o.*m); }, std::move(names)};
}

// Hands: el interruptor de las pistas y la lista de gestos
std::vector<Option> handRows() {
    Option hints = flag("Hand Hints", &GameOptions::handHints, "Off", "On");
    hints.about = "Without controllers, shows the gestures you have not used yet next to your hands. Off and on: all again.";
    // Al elegirla empieza a medir; el valor cuenta por dónde va
    Option rest = list("Neutral Pose", &GameOptions::restStep, {"Default", "Get Ready", "Hold Still", "Done", "Try Again"});
    rest.about = "No controllers: left fist closed, right hand open, palm down, both where they rest. Keep still 2 seconds.";
    std::vector<Option> out{hints, rest};
    for (int i = 0; i < int(HandHint::kCount); ++i) {
        const HandHintInfo& h = handHint(HandHint(i));
        out.push_back({h.name, {}, {}, {}, {h.brief}, h.about, true});
    }
    return out;
}

Option gestureRow() {
    Option o = flag("Extra Gestures", &GameOptions::moreGestures, "Off", "On");
    o.about = "More gestures, more memory.";  // una línea: en este apartado no cabe más
    return o;
}

// Las del original que aquí hacen algo, en su orden. No están las de los gráficos del PC, el punto de mira, invertir el
// eje Y ni la asignación de teclas. Las de Controles, menos la primera, son de las gafas.
const std::vector<Option>& options(OptionsPage p) {
    using G = GameOptions;
    static const std::vector<const char*> kColorNames = {"Green", "Blue", "Amber", "White"};
    static const std::vector<Option> kAll[int(OptionsPage::kCount)] = {
        {list("Difficulty", &G::difficulty, {"Very Easy", "Easy", "Normal", "Hard", "Very Hard"}),
         flag("Save on Rest", &G::saveOnRest), flag("Save on Wait", &G::saveOnWait),
         flag("Save on Travel", &G::saveOnTravel), flag("Solid NPCs in Combat", &G::solidNpcs, "Off", "On"), gestureRow()},
        {bar("Brightness", &G::brightness), bar("HUD Opacity", &G::hudOpacity), list("HUD Color", &G::hudColor, kColorNames),
         flag("Health Bar", &G::handHealth, "HUD", "Left Hand"),
         list("Pip-Boy Color", &G::pipColor, kColorNames),
         flag("Pip-Boy Screen", &G::pipFront, "Wrist", "Large"), flag("Dialogue Subtitles", &G::dialogueSubs),
         flag("General Subtitles", &G::generalSubs), list("Subtitle Height", &G::subtitleHeight, {"Original", "Low", "Lower"}),
         flag("Menu Position", &G::menusFixed, "Follow Head", "Fixed"),
         list("Menu Size", &G::menuSize, {"Small", "Normal", "Large", "Extra Large"}),
         list("Menu Distance", &G::menuDistance, {"Near", "Medium", "Far"}),
         list("Textures (restart)", &G::textures, {"Normal", "High"}),
         flag("Own Textures (restart)", &G::ownTextures, "Off", "On"),
         list("Refresh Rate", &G::refresh, {"72 Hz", "90 Hz"}),
         list("Mode (restart)", &G::renderMode, {"Custom", "Performance", "Performance 2", "Quality"}),
         flag("SpaceWarp", &G::spaceWarp, "Off", "On"),
         list("Antialiasing", &G::antialias, {"Off", "2x", "4x"}), flag("Dynamic Resolution", &G::dynamicResolution, "Off", "On")},
        {volume("Master", G::kMaster), volume("Music", G::kMusic), volume("Foot", G::kFoot), volume("Voice", G::kVoice),
         volume("Effects", G::kEffects), volume("Radio", G::kRadio)},
        {bar("Sensitivity", &G::turnSpeed), flag("Turning", &G::snapTurn, "Smooth", "Snap"),
         flag("Posture", &G::seated, "Standing", "Seated"), flag("Laser Dot", &G::laserDot, "Off", "On"),
         flag("Body Holsters", &G::holsters, "Off", "On"), flag("Grip Draw/Holster", &G::gripStow, "Off", "On"),
         flag("Chest Stimpak", &G::chestStimpak, "Off", "On"),
         flag("Two-Handed Aim", &G::twoHands, "Off", "On"),
         flag("Scopes", &G::scopes, "Off", "On")},
        handRows(),
        // Todo este apartado es nuestro: en el original no hay nada que elegir
        {list("V.A.T.S. Mode", &G::vatsMode, {"Aim", "Classic"}), list("Target Size", &G::vatsSize, {"Small", "Medium", "Large"}),
         list("Target Distance", &G::vatsDistance, {"Near", "Medium", "Far"}),
         list("Bullet Camera", &G::bulletCamera, {"Off", "Kill Shots", "All Shots"})},
        {flag("Fly (B up, A down)", &G::rescueFlight, "Off", "On"), flag("Vertibird (test)", &G::vertibird, "Off", "On")},
    };
    return kAll[std::clamp(int(p), 0, int(OptionsPage::kCount) - 1)];
}

struct Named { const char* key; std::function<float(const GameOptions&)> get; std::function<void(GameOptions&, float)> set; };

// Claves del fichero: las del original cuando existen
// bSolidCombat: en la 2.5 era bSolidNpcs, apagado de fábrica. Aquel no se lee, para que al actualizar quede encendido
const std::vector<Named>& saved() {
    using G = GameOptions;
    auto b = [](const char* k, bool G::* m) { return Named{k, [m](const G& o) { return o.*m ? 1.0f : 0.0f; }, [m](G& o, float v) { o.*m = v != 0; }}; };
    auto f = [](const char* k, float G::* m) { return Named{k, [m](const G& o) { return o.*m; }, [m](G& o, float v) { o.*m = std::clamp(v, 0.0f, 1.0f); }}; };
    auto n = [](const char* k, int G::* m, int top) { return Named{k, [m](const G& o) { return float(o.*m); }, [m, top](G& o, float v) { o.*m = int(std::clamp(v, 0.0f, float(top))); }}; };
    auto s = [](const char* k, int i) { return Named{k, [i](const G& o) { return o.volume[i]; }, [i](G& o, float v) { o.volume[i] = std::clamp(v, 0.0f, 1.0f); }}; };
    auto r = [](const char* k, float HandRest::* m) { return Named{k, [m](const G& o) { return o.rest.*m; }, [m](G& o, float v) { o.rest.*m = std::clamp(v, -1.1f, 1.1f); }}; };
    static const std::vector<Named> kSaved = {
        r("reposoPunoAdelante", &HandRest::ahead), r("reposoPunoDerecha", &HandRest::right), r("reposoPalma", &HandRest::palm),
        n("iDifficulty", &G::difficulty, 4), b("bSaveOnRest", &G::saveOnRest), b("bSaveOnWait", &G::saveOnWait),
        b("bSaveOnTravel", &G::saveOnTravel), b("bSolidCombat", &G::solidNpcs), b("masGestos", &G::moreGestures), b("rescueFlight", &G::rescueFlight), f("brillo", &G::brightness), f("fHudOpacity", &G::hudOpacity),
        n("colorVisor", &G::hudColor, G::kColors - 1), n("colorPipBoy", &G::pipColor, G::kColors - 1), b("saludEnMano", &G::handHealth), b("pipBoyDelante", &G::pipFront),
        b("bDialogueSubtitles", &G::dialogueSubs), b("bGeneralSubtitles", &G::generalSubs),
        n("alturaSubtitulos", &G::subtitleHeight, 2), b("menusQuietos", &G::menusFixed), n("menusTamano", &G::menuSize, 3), n("menusDistancia", &G::menuDistance, 2),
        s("fDefaultMasterVolume", G::kMaster), s("fDefaultMusicVolume", G::kMusic), s("fDefaultFootVolume", G::kFoot),
        s("fDefaultVoiceVolume", G::kVoice), s("fDefaultEffectsVolume", G::kEffects), s("fDefaultRadioVolume", G::kRadio),
        f("giro", &G::turnSpeed), n("vatsModo", &G::vatsMode, 1), n("vatsTamano", &G::vatsSize, 2),
        n("vatsDistancia", &G::vatsDistance, 2), b("puntoRojo", &G::laserDot), b("armasEnCuerpo", &G::holsters), b("agarreGuarda", &G::gripStow), b("estimulantePecho", &G::chestStimpak), b("correr", &G::running), b("fundasSabidas", &G::holsterTold),
        b("dosManos", &G::twoHands), b("miras", &G::scopes), b("pistasManos", &G::handHints), n("gestosSabidos4", &G::handsKnown, (1 << int(HandHint::kCount)) - 1), b("spaceWarp", &G::spaceWarp),
        n("texturas", &G::textures, 1), b("texturasPropias", &G::ownTextures), n("modoRender", &G::renderMode, G::Quality), n("pantallaHz", &G::refresh, 1), n("suavizado", &G::antialias, 2), b("resolucionVariable", &G::dynamicResolution),
        n("camaraBala", &G::bulletCamera, 2), n("novedadesVistas", &G::newsSeen, 100000)};
    return kSaved;
}

}  // namespace

const float* GameOptions::color(int i) {
    static const float kRgb[kColors][3] = {{26, 255, 128}, {46, 207, 255}, {255, 182, 66}, {192, 255, 255}};
    return kRgb[std::clamp(i, 0, kColors - 1)];
}

float GameOptions::volumeGain(Volume v) const {
    static const GameOptions kFactory;
    return volume[v] / kFactory.volume[v];
}

float GameOptions::brightnessGain() const { return std::pow(2.0f, (brightness - 0.5f) * 2); }

// Los multiplicadores de cada nivel (fDiffMultHPByPC* y fDiffMultHPToPC*) no están en el ESM: van en el programa
float GameOptions::damageByPlayer() const {
    static const float k[5] = {2, 1.5f, 1, 0.75f, 0.5f};
    return k[std::clamp(difficulty, 0, 4)];
}
float GameOptions::damageToPlayer() const {
    static const float k[5] = {0.5f, 0.75f, 1, 1.5f, 2};
    return k[std::clamp(difficulty, 0, 4)];
}

bool GameOptions::load(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "r");
    if (!f) return false;
    char key[64];
    float v;
    while (std::fscanf(f, " %63[^= ] = %f", key, &v) == 2)
        if (std::isfinite(v))
            for (const Named& n : saved())
                if (std::string(n.key) == key) n.set(*this, v);
    std::fclose(f);
    return true;
}

bool GameOptions::save(const std::string& path) const {
    const std::string part = path + ".nuevo";  // si se corta a medias, queda el de antes
    FILE* f = std::fopen(part.c_str(), "w");
    if (!f) return false;
    for (const Named& n : saved()) std::fprintf(f, "%s=%.3f\n", n.key, double(n.get(*this)));
    const bool ok = std::fclose(f) == 0;
#ifdef _WIN32
    std::remove(path.c_str());
#endif
    return ok && std::rename(part.c_str(), path.c_str()) == 0;
}

const char* optionsPageName(OptionsPage p) {
    static const char* const k[] = {"Gameplay", "Display", "Audio", "Controls", "Hands", "V.A.T.S.", "Emergency Flight"};
    return k[std::clamp(int(p), 0, int(OptionsPage::kCount) - 1)];
}

std::vector<OptionRow> optionRows(const GameOptions& now, OptionsPage p) {
    GameOptions o = now;
    std::vector<OptionRow> out;
    for (const Option& d : options(p)) {
        OptionRow r;
        r.label = d.label, r.about = d.about;
        if (d.info) {
            r.info = true, r.value = d.names[0];
        } else if (d.bar) {
            r.meter = true;
            r.amount = *d.bar(o);
            r.less = r.amount > 0.001f, r.more = r.amount < 0.999f;
        } else {
            const bool forced = p == OptionsPage::kDisplay && d.list && d.list(o) == &o.textures && o.highAnyway();
            const HandRest usual;
            const bool own = o.rest.ahead != usual.ahead || o.rest.right != usual.right || o.rest.palm != usual.palm;
            r.value = d.list && d.list(o) == &o.restStep && !o.restStep && own ? "Custom" : forced ? d.names.back() : d.names[size_t(d.flag ? int(*d.flag(o)) : std::clamp(*d.list(o), 0, int(d.names.size()) - 1))];
        }
        out.push_back(std::move(r));
        // Los perfiles fijan SpaceWarp, MSAA y resolución dinámica. Conservar los valores de Custom.
        if (p == OptionsPage::kDisplay && o.renderMode != GameOptions::Custom &&
            d.list && d.list(o) == &o.renderMode) break;
    }
    return out;
}

bool changeOption(GameOptions& o, OptionsPage p, int row, int dir) {
    const auto& all = options(p);
    if (row < 0 || row >= int(all.size()) || !dir) return false;
    const Option& d = all[size_t(row)];
    if (d.info) return false;
    if (d.flag) {
        *d.flag(o) = !*d.flag(o);
        if (p == OptionsPage::kHands) o.handsKnown = 0;  // otra vez desde el principio
        return true;
    }
    if (d.list) {  // da la vuelta
        if (d.list(o) == &o.restStep) {
            if (o.restStep == HandCalibration::kReady || o.restStep == HandCalibration::kHold) return false;
            o.restStep = HandCalibration::kReady;
            return true;
        }
        if (d.list(o) == &o.textures && o.highAnyway()) return false;  // ya están altas
        const int n = int(d.names.size());
        *d.list(o) = (*d.list(o) + (dir > 0 ? 1 : n - 1)) % n;
        return true;
    }
    float& v = *d.bar(o);
    const float to = float(std::clamp(int(std::lround(v * kTicks)) + (dir > 0 ? 1 : -1), 0, kTicks)) / kTicks;
    const bool moved = to != v;
    v = to;
    return moved;
}

void resetOptions(GameOptions& o, OptionsPage p) {
    GameOptions factory;
    for (const Option& d : options(p)) {
        if (d.info) continue;
        if (d.flag) *d.flag(o) = *d.flag(factory);
        else if (d.list) *d.list(o) = *d.list(factory);
        else *d.bar(o) = *d.bar(factory);
    }
    if (p == OptionsPage::kHands) o.handsKnown = 0, o.rest = factory.rest;
}

}  // namespace f3
