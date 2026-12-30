#include "world/pipboy_view.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>

#include "world/cell.h"
#include "world/collision.h"

namespace f3 {
namespace {

constexpr int kCanvasW = 1024, kCanvasH = 768;     // el fondo de los menús del Pip-Boy (globals.xml)
constexpr int kCropX = -27, kCropY = 22;           // lo que se ve de él: los menús ocupan de 50 a 905 y de 50 a 712
constexpr float kPipColor[3] = {26, 255, 128};     // el verde de fábrica del Pip-Boy (ajuste del juego)
constexpr int kLocalPixels = 1024;
constexpr float kStep = 26;                        // _scroll_delta de list_box.xml

// Rótulos que en el juego pone el programa (no vienen en los datos): en inglés, como el original
std::string labelOf(const std::string& n) {
    static const std::map<std::string, std::string> kLabels = {
        {"sStats", "STATS"}, {"sInventoryItems", "ITEMS"}, {"sData", "DATA"},
        {"sStatsLVLAbbrev", "LVL"}, {"sStatsHP", "HP"}, {"sHitPointsShort", "HP"}, {"sStatsAP", "AP"}, {"sStatsXP", "XP"},
        {"sStatsCNDAbbrev", "CND"}, {"sStatsRADAbbrev", "RAD"}, {"sStatsEFFAbbrev", "EFF"},
        {"sStatsCrippled", "CRIPPLED"}, {"sStatsNoEffects", "No active effects"}, {"sStatsRadResist", "Rad Resist."},
        {"sStatsStatus", "Status"}, {"sStatsSpecial", "S.P.E.C.I.A.L."}, {"sStatsSkills", "Skills"},
        {"sStatsPerks", "Perks"}, {"sStatsGeneral", "General"},
        {"sInventoryWeight", "Wg"}, {"sInventoryWeightUpper", "WG"}, {"sInventoryDamageResistance", "DR"},
        {"sInventoryCaps", "Caps"}, {"sInventoryDamage", "DAM"}, {"sInventoryValue", "VAL"},
        {"sInventoryCondition", "CND"}, {"sInventoryEffects", "EFFECTS"}};
    auto it = kLabels.find(n);
    return it == kLabels.end() ? std::string() : it->second;
}

const char* markerIcon(int type) {
    static const char* const kIcons[15] = {"undiscovered", "city", "settlement", "encampment", "natural_landmark", "cave", "factory",
                                           "monument", "military", "office", "ruins_town", "ruins_urban", "ruins_sewer", "metro", "vault"};
    return kIcons[type > 0 && type < 15 ? type : 0];
}

std::string cp(const std::string& s) { return utf8ToGameText(s); }
void put(MenuDoc& d, const char* tile, const char* trait, float v) { MenuDoc::set(d.find(tile), trait, v); }
void put(MenuDoc& d, const char* tile, const char* trait, const std::string& v) { MenuDoc::set(d.find(tile), trait, v); }
// Las rutas de los registros no siempre dicen de qué carpeta cuelgan
std::string iconPath(MenuDoc& d, const std::string& p) {
    if (p.empty() || d.hasTexture(p)) return p;
    const std::string in = "Interface\\" + p;
    return d.hasTexture(in) ? in : std::string();
}

}  // namespace

PipboyView::PipboyView(const GameData& data)
    : data_(data), doc_{MenuDoc(data, kCanvasW, kCanvasH, kPipColor, true), MenuDoc(data, kCanvasW, kCanvasH, kPipColor, true),
                        MenuDoc(data, kCanvasW, kCanvasH, kPipColor, true)} {
    for (MenuDoc& d : doc_) d.label = labelOf;
}

bool PipboyView::load(std::string* error) {
    return doc_[0].load("main\\stats_menu.xml", error) && doc_[1].load("main\\inventory_menu.xml", error) &&
           doc_[2].load("main\\map_menu.xml", error);
}

// Rellena una lista (list_box.xml) con copias de su plantilla, desplazada para que se vea la elegida
void PipboyView::list(MenuDoc& d, MenuTile* box, const char* templ, const char* item, const Rows& rows, int selected, float width,
                      const std::function<void(MenuTile*, const PipRow&)>& each, int steps) {
    if (!box) return;
    d.removeKids(box, item);
    const float height = d.number(box, "height"), line = d.lineHeight(2);
    std::vector<float> top{0};
    std::vector<std::string> text;
    for (const PipRow& r : rows) {
        text.push_back(cp(r.text));
        top.push_back(top.back() + line * float(d.lineCount(2, text.back(), width)) + 20);
    }
    const float total = top.back(), room = std::max(0.0f, total - height);
    const bool any = selected >= 0 && size_t(selected) < rows.size();
    float scroll = any ? std::clamp((top[size_t(selected)] + top[size_t(selected) + 1] - height) / 2, 0.0f, room) : 0;
    if (!any) textEnd_ = int(std::ceil(room / kStep)), scroll = float(std::clamp(steps, 0, textEnd_.load())) * kStep;
    scroll = std::ceil(scroll / kStep) * kStep;
    if (any && pointing_) {
        const std::string list = box->name + std::to_string(rows.size());
        if (list != keptOf_) keptOf_ = list, kept_ = scroll;
        else kept_ += float(dragged_ - draggedSeen_) * (total / float(rows.size()));
        kept_ = std::clamp(kept_, top[size_t(selected) + 1] - height, std::max(top[size_t(selected)], top[size_t(selected) + 1] - height));
        kept_ = std::clamp(kept_, 0.0f, std::ceil(room / kStep) * kStep);
        scroll = std::floor(kept_ / kStep) * kStep;
        if (top[size_t(selected) + 1] - scroll > height) scroll = std::ceil(kept_ / kStep) * kStep;
        draggedSeen_ = dragged_;
    } else if (any) {
        keptOf_.clear();
    }
    MenuTile* bar = box->find("lb_scrollbar");
    MenuDoc::set(bar, "_number_of_items", rows.empty() ? 0.0f : std::max(1.0f, std::ceil(total / kStep)));
    MenuDoc::set(bar, "_number_of_visible_items", std::floor(height / kStep));
    MenuDoc::set(bar, "_current_value", scroll / kStep);
    MenuDoc::set(box, "_highlight_y", any ? top[size_t(selected)] - scroll : -1000.0f);
    MenuDoc::set(box, "_selected_height", any ? top[size_t(selected) + 1] - top[size_t(selected)] : 0.0f);
    MenuDoc::set(box, "_enabled", 1.0f);
    for (size_t i = 0; i < rows.size(); ++i) {
        if (top[i + 1] < scroll || top[i] > scroll + height) continue;
        MenuTile* t = d.instance(templ, box);
        if (!t) return;
        MenuDoc::set(t, "string", text[i]);
        MenuDoc::set(t, "_y", top[i]);
        MenuDoc::set(t, "height", top[i + 1] - top[i]);
        MenuDoc::set(t, "listindex", float(i));
        each(t, rows[i]);
    }
}

void PipboyView::scrollText(MenuDoc& d, MenuTile* bar, MenuTile* text, float visible, int scroll) {
    d.changed();
    const float all = d.number(text, "height") + 25;
    const int end = std::max(0, int(std::ceil((all - visible) / 20)));
    MenuDoc::set(bar, "_number_of_items", float(end + 1));
    MenuDoc::set(bar, "_number_of_visible_items", 1.0f);
    MenuDoc::set(bar, "_current_value", float(std::min(scroll, end)));
    textEnd_ = end;
}

void PipboyView::button(MenuDoc& d, const char* name, const std::string& text, int icon) {
    MenuTile* b = d.find(name);
    MenuDoc::set(b, "visible", text.empty() ? 0.0f : 1.0f);
    MenuDoc::set(b, "string", cp(text));
    MenuDoc::set(b, "target", 1.0f);
    MenuDoc::set(b, "_xbox_button", float(icon));
}

// Pestañas de abajo de ITEMS y DATA (tabline.xml): repartidas a lo ancho, con la línea entre ellas
void PipboyView::tabs(MenuDoc& d, const char* line, const std::vector<std::string>& names, int current) {
    MenuTile* t = d.find(line);
    if (!t) return;
    if (!t->find("TabButton"))
        for (size_t i = 0; i < names.size(); ++i) {
            MenuTile* b = d.instance("TabButtonTemplate", t);
            if (!b) return;
            MenuDoc::set(b, "listindex", float(i));
            MenuDoc::set(b, "string", cp(names[i]));
        }
    float used = 0;
    for (auto& k : t->kids)
        if (k->name == "TabButton") used += d.number(k.get(), "width");
    const float gap = std::max(6.0f, (d.number(t, "width") - used) / float(names.size() + 1));
    float x = gap;
    for (auto& k : t->kids)
        if (k->name == "TabButton") {
            MenuDoc::set(k.get(), "_x", x);
            x += d.number(k.get(), "width") + gap;
        }
    MenuDoc::set(t, "_buttoncount", float(names.size()));
    MenuDoc::set(t, "_leftlinelength", gap);
    MenuDoc::set(t, "_currenttab", float(current));
}

void PipboyView::stats(const PipState& s) {
    MenuDoc& d = doc_[0];
    MenuTile* menu = d.find("StatsMenu");
    MenuDoc::set(menu, "user0", float(s.sub));
    MenuDoc::set(menu, "user1", s.rads);
    MenuDoc::set(menu, "user2", 1000.0f);
    MenuDoc::set(menu, "user5", s.hp);
    MenuDoc::set(menu, "user6", s.ap);
    MenuDoc::set(menu, "user7", s.xp);
    MenuDoc::set(menu, "user8", s.level);
    MenuDoc::set(menu, "_rads", std::string("RAD"));
    put(d, "stats_status_container", "user0", float(s.status));
    const bool status = s.sub == PipState::kStatus;
    if (status) {
        static const char* const kPart[6] = {"head", "torso", "leftarm", "rightarm", "leftleg", "rightleg"};
        static const char* const kFile[6] = {"head", "torso", "left_arm", "right_arm", "left_leg", "right_leg"};
        for (int i = 0; i < 6; ++i) {
            const std::string part = std::string("stats_player_") + kPart[i];
            put(d, part.c_str(), "filename", std::string("Interface\\Stats\\") + kFile[i] + (s.limbs[i] > 0 ? ".dds" : "_broken.dds"));
            put(d, (part + "_pct_meter").c_str(), "_value", s.limbs[i]);
            put(d, part.c_str(), "brightness", s.limb < 0 || s.limb == i ? 255.0f : 90.0f);  // la elegida, encendida
        }
        put(d, "stats_player_face", "filename", "Interface\\Stats\\face_0" + std::to_string(s.face) + ".dds");
        put(d, "stats_player_face", "brightness", s.limb <= 0 ? 255.0f : 90.0f);
        put(d, "stats_player_name", "string", cp(s.player));
        button(d, "stats_stimpak_button", s.stimpaks, 21);
        button(d, "stats_healing_mode", s.limb < 0 ? "Heal Limb" : "Stop Healing", 24);
        put(d, "stats_healing_mode", "visible", s.status == 0 && !s.stimpaks.empty() ? 1.0f : 0.0f);
        button(d, "stats_radaway_button", s.radaways, 21);
        button(d, "stats_radx_button", s.radx, 24);
        put(d, "stats_stimpak_button", "visible", s.status == 0 && !s.stimpaks.empty() ? 1.0f : 0.0f);
        put(d, "stats_radaway_button", "visible", s.status == 1 && !s.radaways.empty() ? 1.0f : 0.0f);
        put(d, "stats_radx_button", "visible", s.status == 1 && !s.radx.empty() ? 1.0f : 0.0f);
        put(d, "stats_rad_resist_level", "string", s.radResist);
        MenuTile* rad = d.find("stats_rad_effects_bracket");
        MenuDoc::set(rad, "visible", s.radEffects.empty() ? 0.0f : 1.0f);
        if (rad) {
            d.removeKids(rad, "stats_rad_effects_template_item");
            for (size_t i = 0; i < s.radEffects.size() && i < 6; ++i)
                if (MenuTile* t = d.instance("stats_rad_effects_template", rad)) {
                    MenuDoc::set(t, "listindex", float(i));
                    MenuDoc::set(t, "string", s.radEffects[i].first);
                    MenuDoc::set(t, "user1", cp(s.radEffects[i].second));
                }
        }
        MenuTile* box = d.find("stats_effects_container");
        MenuDoc::set(box, "height", 400.0f);
        const bool effects = s.status == 2;
        list(d, box, "stats_effects_template", "stats_effects_template_item", effects ? s.rows : Rows{}, -1, 0,
             [](MenuTile* t, const PipRow& r) {
                 MenuDoc::set(t, "user0", cp(r.text));
                 MenuDoc::set(t, "user1", cp(r.value));
             });
        put(d, "stats_no_effects", "visible", effects && s.rows.empty() ? 1.0f : 0.0f);
    }
    static const char* const kBox[5] = {"", "stats_special_container", "stats_skills_container", "stats_perks_container", "stats_general_container"};
    for (int i = 1; i < 5; ++i) {
        MenuTile* box = d.find(kBox[i]);
        const bool on = s.sub == i;
        if (!on) {
            MenuDoc::set(box, "_enabled", 0.0f);
            continue;
        }
        MenuDoc::set(box, "height", (d.lineHeight(2) + 20) * 9);
        MenuDoc::set(box, "_enabled", 1.0f);
        const bool extra = std::any_of(s.rows.begin(), s.rows.end(), [](const PipRow& r) { return !r.extra.empty(); });
        MenuDoc::set(box, "user0", extra && i < 3 ? 1.0f : 0.0f);
        d.changed();
        const float text = d.number(box, "width") - 110;
        list(d, box, "stats_list_template", "stats_list_template_item", s.rows, s.selected, i > 2 ? text : 0, [&](MenuTile* t, const PipRow& r) {
            MenuDoc::set(t, "user1", r.value.empty() ? std::string("-1") : cp(r.value));
            MenuDoc::set(t, "user0", r.extra.empty() ? 0.0f : 1.0f);
            MenuDoc::set(t, "user2", r.extra);
            if (r.value.find('/') != std::string::npos) MenuDoc::set(t->find("stats_list_template_number"), "visible", 1.0f);
            if (MenuTile* l = t->find("ListItemText"); l && i > 2) MenuDoc::set(l, "wrapwidth", text);
        });
    }
    const std::string icon = iconPath(d, s.icon);
    const bool about = !status && s.sub != PipState::kGeneral && (!icon.empty() || !s.text.empty());
    put(d, "stats_icon", "filename", icon);
    put(d, "stats_icon", "visible", about ? 1.0f : 0.0f);
    put(d, "stats_description", "string", cp(s.text));
    if (about) scrollText(d, d.find("stats_description_scrollbar"), d.find("stats_description"), 175, s.scroll);
    static const char* const kKarma[5] = {"evil", "bad", "neutral", "good", "saintly"};
    put(d, "stats_karma_alignment", "string", cp(s.karmaTitle));
    put(d, "stats_karma_title", "string", s.karmaValue);
    put(d, "stats_karma_image", "filename", std::string("Interface\\Icons\\PipboyImages\\Karma Icons\\karma_") + kKarma[std::clamp(s.karma, 0, 4)] + ".dds");
}

void PipboyView::items(const PipState& s) {
    MenuDoc& d = doc_[1];
    put(d, "IM_Headline_PlayerWGInfo", "_value", s.weight);
    put(d, "IM_Headline_PlayerHPInfo", "_value", s.hp);
    put(d, "IM_Headline_PlayerDRInfo", "_value", s.dr);
    put(d, "IM_Headline_PlayerCapsInfo", "_value", s.caps);
    MenuTile* box = d.find("IM_InventoryList");
    Rows rows = s.rows;
    for (PipRow& r : rows)
        if (r.action && !r.value.empty()) r.text += " " + r.value;
    list(d, box, "IM_InventoryListTemplate", "IM_InventoryListTemplateRect", rows, s.selected, 300, [](MenuTile* t, const PipRow& r) {
        MenuDoc::set(t->find("IM_Template_ItemMarker"), "visible", r.mark ? 1.0f : 0.0f);
    });
    // El hueco del marcador sale en lo que se puede poner (armas y ropa) y no se lleva puesto
    const bool wear = s.sub < 2 && !s.rows.empty() && !s.rows[0].action;
    MenuDoc::set(d.find("InventoryMenu"), "_equippableitem", wear ? 1.0f : 0.0f);
    button(d, "IM_EquipButton", s.buttonA, 21);
    button(d, "IM_DropButton", s.buttonY, 24);
    put(d, "IM_RepairButton", "visible", 0.0f);
    put(d, "IM_HotkeyButton", "visible", 0.0f);
    button(d, "IM_CancelButton", s.keyring ? "Close Keyring" : "", 22);
    const std::string icon = iconPath(d, s.icon);
    put(d, "IM_ItemIcon", "filename", icon);
    put(d, "IM_ItemIcon", "visible", icon.empty() ? 0.0f : 1.0f);
    MenuTile* info = d.find("IM_ItemInfoRect");
    auto card = [&](const char* name, const std::string& value) {
        MenuTile* t = info ? info->find(name) : nullptr;
        MenuDoc::set(t, "_value", cp(value));
        MenuDoc::set(t, "visible", value.empty() ? 0.0f : 1.0f);
        return t;
    };
    const PipState::Item none, &it = s.item.shown ? s.item : none;
    // El número con su signo tiene que caber en un renglón de la casilla: con cuatro cifras (Fat Man), más junto
    cardFits_ = true;
    auto stat = [&](const char* name, const std::string& value) {
        MenuTile* t = card(name, value);
        MenuTile* text = t ? t->find("CI_ValueText") : nullptr;
        const size_t cut = value.find(" (");
        if (!text || cut == std::string::npos || cut + 2 >= value.size()) return;
        d.changed();
        const float room = d.number(text, "wrapwidth");
        const int font = int(d.number(text, "font"));
        const std::string n = value.substr(0, cut), sign(1, value[cut + 2]);
        for (const std::string& s : {value, n + "(" + sign + ")", n + " " + sign, n + sign}) {
            MenuDoc::set(t, "_value", cp(s));
            cardFits_ = d.textWidth(font, cp(s)) <= room;
            if (cardFits_) break;
        }
        d.changed();
    };
    stat("DPSInfo", it.damage);
    stat("DamageResistInfo", it.dr);
    card("WeightInfo", it.weight);
    card("ValueInfo", it.value);
    MenuTile* cond = info ? info->find("ConditionInfo") : nullptr;
    MenuDoc::set(cond, "_value", std::string(" "));
    MenuDoc::set(cond, "visible", it.condition >= 0 ? 1.0f : 0.0f);
    MenuDoc::set(cond, "user5", std::clamp(it.condition, 0.0f, 1.0f));
    MenuDoc::set(card("AmmoInfo", it.ammoCount), "_title", cp(it.ammo));
    // Los efectos van en la fila de abajo; si ya la ocupan el estado y la munición, en la siguiente
    MenuTile* fx = card("EffectsInfo", it.effects);
    const bool busy = it.condition >= 0 || !it.ammoCount.empty();
    if (info) MenuDoc::set(fx, "y", d.number(info, "height") / 2 * (busy ? 2.0f : 1.0f));
    tabs(d, "IM_Tabline", {"Weapons", "Apparel", "Aid", "Misc", "Ammo"}, s.sub);
}

void PipboyView::map(const PipState& s, bool world) {
    MenuDoc& d = doc_[2];
    MenuTile* parent = d.find(world ? "MM_WorldMap_ParentImage" : "MM_LocalMap_ParentImage");
    MenuTile* me = d.find(world ? "MM_WorldMapCursor" : "MM_LocalMapCursor");
    if (!parent) return;
    if (world) {
        if (!s.mapTexture.empty()) MenuDoc::set(parent, "filename", iconPath(d, s.mapTexture));
    } else {
        if (s.local && s.local != drawn_) {
            d.putTexture("mapa_local", kLocalPixels, kLocalPixels, drawLocalMap(*s.local, kLocalPixels));
            drawn_ = s.local;
        }
        MenuDoc::set(parent, "filename", std::string("mapa_local"));
    }
    MenuDoc::set(parent, "visible", 1.0f);
    MenuDoc::set(parent, "_magnification", s.zoom);
    MenuDoc::set(parent, "user0", s.zoom < 1 ? 26.0f : 34.0f);
    MenuDoc::set(parent, "user1", 30.0f);
    MenuDoc::set(parent, "user2", 32.0f);
    d.changed();
    // Lo elegido, en el centro de la ventana
    MenuDoc::set(parent, "dragdeltax", 427.5f - s.atU * d.number(parent, "width"));
    MenuDoc::set(parent, "dragdeltay", 250.0f - s.atV * d.number(parent, "height"));
    for (const char* n : {"MapMarker", "WorldMapQuestMarker", "LocalMapQuestMarker"}) d.removeKids(parent, n);
    for (const PipDot& p : s.dots) {
        if (p.u < 0 || p.v < 0 || p.u > 1 || p.v > 1) continue;
        const bool quest = p.kind == PipDot::kQuest || p.kind == PipDot::kMarker;  // la misma plantilla para los dos
        MenuTile* t = d.instance(quest ? (world ? "WorldMapQuestMarkerTemplate" : "LocalMapQuestMarkerTemplate") : "MapMarkerTemplate", parent);
        if (!t) break;
        MenuDoc::set(t, "_x", p.u);
        MenuDoc::set(t, "_y", p.v);
        MenuDoc::set(t, "_selected", p.selected ? 1.0f : 0.0f);
        if (quest) MenuDoc::set(t, "zoom", -1.0f);
        if (p.light < 1) MenuDoc::set(t, "alpha", 255 * p.light);
        if (p.kind == PipDot::kFriend) {  // la antena de los avisos de radio del juego: 76 puntos en medio de un dibujo de 128
            const float width = (s.zoom < 1 ? 32.0f : 42.0f) * (p.selected ? 1.5f : 1.0f), k = width / 76;
            MenuDoc::set(t, "width", width);
            MenuDoc::set(t, "zoom", 100 * k);
            MenuDoc::set(t, "cropx", 25 * k);
            MenuDoc::set(t, "cropy", 26 * k);
            MenuDoc::set(t, "depth", 12.0f);  // encima de los sitios
        }
        MenuDoc::set(t, "filename", p.kind == PipDot::kMarker ? std::string("Interface\\HUD\\glow_hud_compass_pc_marker.dds")
                                    : p.kind == PipDot::kFriend ? std::string("Interface\\Icons\\Message Icons\\glow_message_radio_tower.dds")
                                    : quest ? std::string("Interface\\HUD\\glow_hud_compass_objective_marker.dds")
                                    : p.kind == PipDot::kDoor ? std::string("Interface\\Icons\\Local Map\\icon_local_door.dds")
                                                              : std::string("Interface\\Icons\\World Map\\icon_map_") + markerIcon(p.kind == PipDot::kPlace ? p.type : 0) + ".dds");
    }
    MenuDoc::set(me, "visible", 1.0f);
    MenuDoc::set(me, "_x", s.meU);
    MenuDoc::set(me, "_y", s.meV);
    MenuDoc::set(me, "rotateangle", s.yaw * 57.29578f + 22);  // la punta del dibujo mira 22 grados a la izquierda
    put(d, "MM_MapHighlightBox", "_title", s.highlight.empty() ? std::string(" ") : cp(s.highlight));  // vacío saldría un 0
    put(d, "MM_HighlightLocationName", "wrapwidth", 420.0f);  // los objetivos largos, en varias líneas
}

void PipboyView::data(const PipState& s) {
    MenuDoc& d = doc_[2];
    put(d, "MM_Headline_LocationInfo", "string", cp(s.place));
    put(d, "MM_Headline_TimeDateInfo", "string", cp(s.date));
    tabs(d, "MM_Tabline", {"Local Map", "World Map", "Quests", "Notes", "Radio"}, s.sub);
    button(d, "MM_ButtonA", s.buttonA, 21);
    button(d, "MM_ButtonX", s.buttonY, 24);
    if (s.sub == PipState::kLocalMap || s.sub == PipState::kWorldMap) map(s, s.sub == PipState::kWorldMap);
    static const char* const kBox[3] = {"MM_QuestsList", "MM_NotesList", "MM_RadioStationList"};
    for (int i = 0; i < 3; ++i) {
        const bool on = s.sub == PipState::kQuests + i;
        MenuDoc::set(d.find(kBox[i]), "_enabled", on ? 1.0f : 0.0f);
        if (on)
            list(d, d.find(kBox[i]), "MM_ListMarkerTemplate", "MM_ListItem", s.rows, s.selected, 310, [&](MenuTile* t, const PipRow& r) {
                MenuDoc::set(t, "_selected", r.mark ? 1.0f : 0.0f);
                MenuDoc::set(t, "_textalpha", r.dim ? 110.0f : 255.0f);
            });
    }
    // Lado derecho: objetivos, texto o imagen
    const int type = !s.objectives.empty() ? 4 : !s.image.empty() ? 2 : !s.text.empty() ? 1 : 0;
    MenuTile* side = d.find("MM_DataRect");
    MenuDoc::set(side, "visible", type ? 1.0f : 0.0f);
    MenuDoc::set(side, "_itemtype", float(type));
    if (type == 4) {
        list(d, d.find("MM_QuestObjectivesList"), "MM_ListMarkerTemplate", "MM_ListItem", s.objectives, -1, 310, [](MenuTile* t, const PipRow& r) {
            MenuDoc::set(t, "_selected", r.mark ? 1.0f : 0.0f);
            MenuDoc::set(t, "_showemptymarker", 1.0f);
            MenuDoc::set(t, "_textalpha", r.dim ? 110.0f : 255.0f);
        }, s.scroll);
    } else if (type == 2) {
        put(d, "MM_DataImage", "filename", iconPath(d, s.image));
    } else if (type == 1) {
        put(d, "MM_DataText", "string", cp(s.text));
        scrollText(d, d.find("MM_TextScrollbar"), d.find("MM_DataText"), d.number(d.find("MM_DataTextRect"), "height"), s.scroll);
    }
    static const char* const kWave[3] = {"forward", "backward", "left"};
    put(d, "MM_Waveform", "filename", std::string("Interface\\Radio Wave\\") + kWave[std::clamp(s.waveImage, 0, 2)] + ".dds");
    put(d, "MM_Waveform", "_corrida", s.wave);
    put(d, "MM_Waveform", "visible", s.tuned ? 1.0f : 0.0f);
}

// Lo que se puede señalar en lo que se acaba de pintar
void PipboyView::collect(const PipState& s) {
    hits_ = {};
    MenuDoc& d = doc_[std::clamp(s.tab, 0, 2)];
    float r[4];
    const auto add = [&](MenuTile* t, int kind, int index, float pad = 0) {
        if (t && d.where(t, r)) hits_.add((r[0] - pad - kCropX) / kW, (r[1] - pad - kCropY) / kH, (r[2] + pad - kCropX) / kW, (r[3] + pad - kCropY) / kH, kind, index);
    };
    const auto press = [&](const char* name, int input) { if (MenuTile* t = d.find(name); t && d.number(t, "visible") != 0) add(t, MenuHit::kButton, input, 6); };
    constexpr int kAccept = 4, kBack = 5, kAlt = 8;
    const auto rows = [&](const char* name, const char* item) {
        MenuTile* box = d.find(name);
        float b[4];
        if (!box || !d.where(box, b)) return;
        for (auto& k : box->kids)
            if (k->name == item && d.where(k.get(), r)) {
                const int i = int(d.number(k.get(), "listindex"));
                const float y0 = (r[1] - kCropY) / kH, y1 = (r[3] - kCropY) / kH;
                hits_.add((std::min(b[0], r[0]) - kCropX) / kW, (r[1] - kCropY) / kH, (std::max(b[2], r[2]) - kCropX) / kW, (r[3] - kCropY) / kH, MenuHit::kRow, i);
                // "SOLTAR < 1 DE 4 >": sus flechas
                if (size_t(i) >= s.rows.size() || !s.rows[size_t(i)].action || s.rows[size_t(i)].value.compare(0, 1, "<")) continue;
                const std::string t = cp(s.rows[size_t(i)].text + " " + s.rows[size_t(i)].value);
                const size_t from = t.find('<');
                if ( !d.where(k->find("ListItemText"), r)) continue;
                const float x0 = r[0] + d.textWidth(2, t.substr(0, from)), x1 = r[0] + d.textWidth(2, t), mid = (x0 + x1) / 2;
                hits_.add((x0 - 14 - kCropX) / kW, y0, (mid - kCropX) / kW, y1, MenuHit::kLess, i), hits_.add((mid - kCropX) / kW, y0, (x1 + 20 - kCropX) / kW, y1, MenuHit::kMore, i);
            }
        hits_.step = std::max(hits_.step, (d.lineHeight(2) + 20) / kH);
    };
    const auto text = [&](MenuTile* t) {
        if (textEnd_ <= 0) return;
        add(t, MenuHit::kText, 0);
        if (hits_.step <= 0) hits_.step = (d.lineHeight(2) + 20) / kH;
    };
    if (s.tab == PipState::kStats) {
        static const char* const kSub[5] = {"status", "SPECIAL", "skills", "perks", "general"};
        for (int i = 0; i < 5; ++i) add(d.find(std::string("stats_tailline_") + kSub[i]), MenuHit::kSub, i - s.sub, 4);
        add(d.find("stats_title"), MenuHit::kTab, 1, 8);
        static const char* const kBox[5] = {"", "stats_special_container", "stats_skills_container", "stats_perks_container", "stats_general_container"};
        if (s.sub > 0 && s.sub < 5) rows(kBox[s.sub], "stats_list_template_item"), text(d.find("stats_description"));
        if (s.sub) return;
        static const char* const kPick[3] = {"stats_CND_button", "stats_RAD_button", "stats_EFF_button"};
        for (int i = 0; i < 3; ++i) add(d.find(kPick[i]), MenuHit::kPick, i, 6);
        if (s.status == 0) {
            static const char* const kPart[6] = {"head", "torso", "leftarm", "rightarm", "leftleg", "rightleg"};
            for (int i = 0; i < 6; ++i) add(d.find(std::string("stats_player_") + kPart[i]), MenuHit::kLimb, i);
        }
        press("stats_stimpak_button", kAccept), press("stats_healing_mode", kAlt), press("stats_radaway_button", kAccept), press("stats_radx_button", kAlt);
    } else if (s.tab == PipState::kItems) {
        add(d.find("IM_Headline_Title"), MenuHit::kTab, 1, 8);
        int i = 0;
        if (MenuTile* line = d.find("IM_Tabline"))
            for (auto& k : line->kids) if (k->name == "TabButton") add(k.get(), MenuHit::kSub, i++ - s.sub, 4);
        rows("IM_InventoryList", "IM_InventoryListTemplateRect");
        press("IM_EquipButton", kAccept), press("IM_DropButton", kAlt), press("IM_CancelButton", kBack);
    } else {
        add(d.find("MM_Headline_Title"), MenuHit::kTab, 1, 8);
        int i = 0;
        if (MenuTile* line = d.find("MM_Tabline"))
            for (auto& k : line->kids) if (k->name == "TabButton") add(k.get(), MenuHit::kSub, i++ - s.sub, 4);
        press("MM_ButtonA", kAccept), press("MM_ButtonX", kAlt);
        static const char* const kBox[3] = {"MM_QuestsList", "MM_NotesList", "MM_RadioStationList"};
        if (s.sub >= PipState::kQuests && s.sub <= PipState::kRadio) {
            rows(kBox[s.sub - PipState::kQuests], "MM_ListItem");
            text(!s.objectives.empty() ? d.find("MM_QuestObjectivesList") : s.image.empty() ? d.find("MM_DataTextRect") : nullptr);
            return;
        }
        MenuTile* map = d.find(s.sub == PipState::kWorldMap ? "MM_WorldMap_ParentImage" : "MM_LocalMap_ParentImage");
        if (!map) return;
        hits_.map[0] = d.number(map, "width") / kW, hits_.map[1] = d.number(map, "height") / kH;
        // Las marcas, en el mismo orden en que se pusieron
        size_t at = 0;
        for (auto& k : map->kids) {
            if (k->name != "MapMarker" && k->name != "WorldMapQuestMarker" && k->name != "LocalMapQuestMarker") continue;
            while (at < s.dots.size() && (s.dots[at].u < 0 || s.dots[at].v < 0 || s.dots[at].u > 1 || s.dots[at].v > 1)) ++at;
            if (at >= s.dots.size()) break;
            if (s.dots[at].row >= 0) add(k.get(), MenuHit::kDot, s.dots[at].row, 8);
            ++at;
        }
    }
}

void PipboyView::render(const PipState& s, std::vector<uint8_t>& out) {
    canvas_.assign(size_t(kCanvasW) * kCanvasH * 4, 0);
    textEnd_ = 0;
    pointing_ = s.pointing, dragged_ = s.dragged;
    const int tab = std::clamp(s.tab, 0, 2);
    if (tab == PipState::kStats) stats(s);
    else if (tab == PipState::kItems) items(s);
    else data(s);
    doc_[tab].draw(canvas_);
    collect(s);
    // Recorte con la proporción de la pantalla del modelo; donde se sale del lienzo se repite su borde
    out.resize(size_t(kW) * kH * 4);
    for (int y = 0; y < kH; ++y)
        for (int x = 0; x < kW; ++x) {
            const int sx = std::clamp(x + kCropX, 0, kCanvasW - 1), sy = std::clamp(y + kCropY, 0, kCanvasH - 1);
            uint8_t* o = &out[(size_t(y) * kW + size_t(x)) * 4];
            std::memcpy(o, &canvas_[(size_t(sy) * kCanvasW + size_t(sx)) * 4], 3);
            o[3] = 255;
        }
}

// ------------------------------------------------------------------ mapa local

std::vector<uint8_t> drawLocalMap(const PipLocal& l, int n) {
    const float k = float(n) / l.size, none = -1e30f;
    std::vector<float> z(size_t(n) * size_t(n), none), slope(size_t(n) * size_t(n), 0);
    std::vector<uint8_t> wall(size_t(n) * size_t(n), 0);
    const float top = l.feet + 180, cut = l.feet + 70;  // lo de encima (techos, pisos de arriba) no se ve
    for (const CollisionTri& t : l.tris) {
        const float ux = t.b[0] - t.a[0], uy = t.b[1] - t.a[1], uz = t.b[2] - t.a[2];
        const float vx = t.c[0] - t.a[0], vy = t.c[1] - t.a[1], vz = t.c[2] - t.a[2];
        const float nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
        const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
        if (len < 1e-3f) continue;
        const float* p[3] = {t.a, t.b, t.c};
        float px[3], py[3];
        for (int i = 0; i < 3; ++i) px[i] = (p[i][0] - l.x0) * k, py[i] = float(n) - (p[i][1] - l.y0) * k;
        if (std::fabs(nz) / len < 0.5f) {
            // Pared: se dibuja por donde la corta un plano a la altura del pecho
            float ex[2], ey[2];
            int m = 0;
            for (int i = 0; i < 3 && m < 2; ++i) {
                const int j = (i + 1) % 3;
                const float za = p[i][2] - cut, zb = p[j][2] - cut;
                if ((za < 0) == (zb < 0)) continue;
                const float f = za / (za - zb);
                ex[m] = px[i] + (px[j] - px[i]) * f, ey[m++] = py[i] + (py[j] - py[i]) * f;
            }
            if (m < 2) continue;
            const int steps = int(std::max(std::fabs(ex[1] - ex[0]), std::fabs(ey[1] - ey[0]))) + 1;
            for (int i = 0; i <= steps; ++i) {
                const int x = int(ex[0] + (ex[1] - ex[0]) * float(i) / float(steps)), y = int(ey[0] + (ey[1] - ey[0]) * float(i) / float(steps));
                for (int dy = 0; dy < 2; ++dy)
                    for (int dx = 0; dx < 2; ++dx)
                        if (x + dx >= 0 && y + dy >= 0 && x + dx < n && y + dy < n) wall[size_t(y + dy) * size_t(n) + size_t(x + dx)] = 1;
            }
            continue;
        }
        const float area = (px[1] - px[0]) * (py[2] - py[0]) - (px[2] - px[0]) * (py[1] - py[0]);
        if (std::fabs(area) < 1e-4f) continue;
        const int x0 = std::max(0, int(std::min({px[0], px[1], px[2]}))), x1 = std::min(n - 1, int(std::max({px[0], px[1], px[2]})));
        const int y0 = std::max(0, int(std::min({py[0], py[1], py[2]}))), y1 = std::min(n - 1, int(std::max({py[0], py[1], py[2]})));
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                const float fx = float(x) + 0.5f, fy = float(y) + 0.5f;
                const float w1 = ((fx - px[0]) * (py[2] - py[0]) - (px[2] - px[0]) * (fy - py[0])) / area;
                const float w2 = ((px[1] - px[0]) * (fy - py[0]) - (fx - px[0]) * (py[1] - py[0])) / area;
                if (w1 < 0 || w2 < 0 || w1 + w2 > 1) continue;
                const float h = t.a[2] + uz * w1 + vz * w2;
                const size_t at = size_t(y) * size_t(n) + size_t(x);
                if (h > top || h <= z[at]) continue;
                z[at] = h;
                // Luz desde el noroeste
                const float s = nz < 0 ? -1.0f : 1.0f;
                slope[at] = std::max(0.0f, s * (-0.45f * nx + 0.45f * ny + 0.77f * nz) / len);
            }
    }
    std::vector<uint8_t> out(size_t(n) * size_t(n) * 4, 0);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const size_t at = size_t(y) * size_t(n) + size_t(x);
            float c = 0;
            if (z[at] > none) {
                const float depth = std::clamp((l.feet - z[at]) / 1500, -0.12f, 0.6f);  // más hondo, más oscuro
                c = 120 * slope[at] * (1 - depth);
                // Los bordes de las cosas, claros
                float jump = 0;
                for (int d : {1, n})
                    if (at + size_t(d) < z.size() && z[at + size_t(d)] > none) jump = std::max(jump, std::fabs(z[at + size_t(d)] - z[at]));
                if (jump > 28) c += 70;
            }
            if (wall[at]) c = 235;
            uint8_t* o = &out[at * 4];
            o[0] = o[1] = o[2] = uint8_t(std::clamp(c, 0.0f, 255.0f));
            o[3] = z[at] > none || wall[at] ? 255 : 0;  // donde no hay nada se ve el fondo de la pantalla
            if (l.fogW < 2 || !o[3]) continue;
            // Lo que no se ha visitado, a oscuras: suave entre las esquinas de la cuadrícula
            const float gx = std::clamp((l.x0 + (float(x) + 0.5f) / k - l.fogX) / l.fogStep, 0.0f, float(l.fogW) - 1.001f);
            const float gy = std::clamp((l.y0 + (float(n - y) - 0.5f) / k - l.fogY) / l.fogStep, 0.0f, float(l.fogW) - 1.001f);
            const size_t c0 = size_t(int(gy)) * size_t(l.fogW) + size_t(int(gx)), c1 = c0 + size_t(l.fogW);
            const float fx = gx - std::floor(gx), fy = gy - std::floor(gy);
            const float light = (l.fog[c0] * (1 - fx) + l.fog[c0 + 1] * fx) * (1 - fy) + (l.fog[c1] * (1 - fx) + l.fog[c1 + 1] * fx) * fy;
            o[3] = uint8_t(255 * std::clamp(light, 0.0f, 1.0f));
        }
    return out;
}

}  // namespace f3
