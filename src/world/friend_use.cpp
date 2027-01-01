// Puertas y ordenadores en la partida de un amigo (GameWorld; ver net/use.h y friend_items.h).
//   - Una puerta abierta la mueve el invitado al momento y se lo cuenta al anfitrión, que hace lo mismo en la suya.
//   - Una cerrada con llave la abre la llave de cualquiera de los dos. Si no la tienen, el invitado, con sus ganzúas y su habilidad.
//   - Un ordenador lo piratea el invitado con su Ciencia. El menú lo lleva el anfitrión, con sus condiciones y sus guiones: es a
//     sus puertas y a sus torretas a las que manda. Cada uno puede tener el suyo abierto.
//   - Lo que corre un guion espera a que el anfitrión no tenga un menú delante: su mundo está parado.
#include <algorithm>

#include "net/use.h"
#include "world/game_world.h"
#include "world/help_signal.h"

namespace f3 {
using f3net::Use;
namespace {
constexpr uint32_t P = QuestRuntime::kPlayerRef;
constexpr double kPatience = 5;     // s esperando a que conteste
constexpr size_t kLongText = 120;   // letras: más, en una página aparte

Use about(Use::What what, uint32_t ref, uint32_t value = 0) {
    Use u;
    u.what = what, u.ref = ref, u.value = value;
    return u;
}
}  // namespace

// ------------------------------------------------------------------ el invitado

bool GameWorld::visitDoor(uint32_t id) {
    const RefState* s = ref(id);
    return trade && !trade->lookOnly() && s && s->enabled && s->baseType == fourcc("DOOR") && !s->inaccessible && !s->parentOnly;
}

bool GameWorld::visitTerminal(uint32_t id) {
    const RefState* s = ref(id);
    return s && s->enabled && s->baseType == fourcc("TERM") && !s->inaccessible && !s->parentOnly;
}

bool GameWorld::visitUsable(uint32_t id) { return visitDoor(id) || visitTerminal(id) || lendKind(id) != Lend::kNothing || partyUsable(id); }

void GameWorld::askHost(const Use& u) {
    waits_ = {u.ref, time_};
    trade->use(u);
}

bool GameWorld::visitLock(uint32_t id) {
    if (!visiting_ || !visitDoor(id) || !doorLocked(id)) return false;
    if (!waits_.ref) askHost(about(Use::What::kOpen, id));
    return true;
}

// true si es una de estas dos cosas
bool GameWorld::visitUse(uint32_t id) {
    if (visitTerminal(id)) {
        if (trade && !waits_.ref) {
            if (trade->lookOnly()) trade->use(about(Use::What::kOpen, id));  // solo lo dice
            else askHost(about(Use::What::kOpen, id));
        }
        return true;
    }
    if (!visitDoor(id) || ref(id)->teleport) return false;
    if (visitLock(id) || view_.doorMoving(id)) return true;
    const bool open = !ref(id)->open;
    const Use u = about(Use::What::kDoor, id, open);
    if (!hasActivate(id)) setOpen(id, open), trade->use(u);
    else if (!waits_.ref) askHost(u);  // con guion, lo que decida allí
    return true;
}

void GameWorld::visitPress(int index) {
    if (waits_.ref) return;  // aún no ha contestado a la anterior
    Use u = about(Use::What::kChoose, termRef_);
    u.form = termBase_;
    const size_t n = termItems_.size();
    if (termPage_) u.value = Use::kAgain;
    else if (index >= 0 && size_t(index) < n) u.value = termItems_[size_t(index)].index;
    else if (size_t(index) == n && termDeeper_) u.value = Use::kBack;
    else {
        u.value = Use::kExit;
        trade->use(u);
        return visitScreenOff();
    }
    askHost(u);
}

void GameWorld::visitScreenOff() {
    waits_ = {};
    if (menu_.kind != MessageBox::kTerminal) return;
    menu_ = MessageBox{};
    menu_.kind = MessageBox::kNotification;
    termItems_.clear();
    termPage_ = termDeeper_ = false;
}

void GameWorld::tickAsked() {
    if (!waits_.ref || time_ - waits_.at < kPatience) return;
    visitScreenOff();
    notify(help_text::kNoReply);
}

void GameWorld::visitScreen(const Use& u) {
    MessageBox m;
    std::vector<TermItem> all;
    if (!readTerminal(u.form, m, all)) return;
    termRef_ = u.ref, termBase_ = u.form;
    termPage_ = false, termDeeper_ = u.deeper;
    termItems_.clear();
    for (uint8_t i : u.options)
        if (i < all.size()) m.buttons.push_back(all[i].text), termItems_.push_back(all[i]);
    if (u.deeper) m.buttons.push_back("Back");
    m.buttons.push_back("Exit");
    if (u.view != Use::View::kMenu) {
        MessageBox other;
        std::vector<TermItem> lines;
        if (readTerminal(u.from, other, lines) && u.line < lines.size()) {
            const TermItem& it = lines[u.line];
            if (u.view == Use::View::kNote) return showTerminalPage(it.note, it.text, noteText(it.note));
            if (u.view == Use::View::kPage) return showTerminalPage(0, it.text, it.result);
            if (!it.result.empty()) m.text = it.result;
        }
    }
    openMenu(m);
}

void GameWorld::hostAnswers(const Use& u) {
    if (!visiting_) return;
    using W = Use::What;
    const bool mine = waits_.ref == u.ref;
    RefState* s = ref(u.ref);
    if (!s) return;
    switch (u.what) {
        case W::kLock: {
            s->locked = (u.value & 1) != 0, s->lockDiff = uint8_t(u.value >> 8);
            if (s->locked || !waits_.ref || lockRef(waits_.ref) != u.ref) return;
            const RefState* door = ref(waits_.ref);
            if (door && door->teleport) notify(help_text::kUnlocked);
            waits_ = {};
            return;
        }
        case W::kScreen:
            if (!mine) return;
            waits_ = {};
            // Mientras llegaba ha abierto otra cosa
            if (hookMenu_ || (menuOpen() && menu_.kind != MessageBox::kTerminal)) {
                Use no = about(W::kChoose, u.ref, Use::kExit);
                no.form = u.form;
                return trade->use(no);
            }
            return visitScreen(u);
        case W::kTell: return showMessage(u.form);
        case W::kEnd:
            if (mine || (menuOpen() && termRef_ == u.ref)) visitScreenOff();
            return;
        case W::kNo:
            if (!mine) return;
            waits_ = {};
            if (u.why == Use::Why::kBusy) return notify(help_text::kHostBusy);
            if (u.why == Use::Why::kNotAllowed) return notify(help_text::kAskFirst);
            if (u.why != Use::Why::kLocked || menuOpen()) return;
            if (s->baseType == fourcc("TERM")) {
                if (tryTerminal(u.ref)) askHost(about(W::kHacked, u.ref));  // tiene la contraseña
                return;
            }
            if (RefState* k = ref(lockRef(u.ref))) k->locked = true, k->lockDiff = uint8_t(u.value);
            if (tryLock(u.ref)) trade->use(about(W::kUnlocked, u.ref, 1));  // tiene la llave
            return;
        default: return;
    }
}

// ------------------------------------------------------------------ el anfitrión

void GameWorld::tellLock(uint32_t id) {
    const RefState* s = ref(id);
    if (trade && !visiting_ && s) trade->use(about(Use::What::kLock, id, uint32_t(s->locked) | uint32_t(s->lockDiff) << 8));
}

void GameWorld::guestUses(const Use& u) {
    if (visiting_ || !trade) return;
    using W = Use::What;
    auto no = [&](Use::Why why, uint32_t value = 0) {
        Use n = about(W::kNo, u.ref, value);
        n.why = why;
        trade->use(n);
    };
    const bool busy = menuOpen() || hookMenu_ || conversation_ || !cellReady_;
    const RefState* s = ref(u.ref);
    const bool door = s && s->baseType == fourcc("DOOR"), term = s && s->baseType == fourcc("TERM");
    if ((!door && !term) || !s->enabled || !here(*s) || s->inaccessible || s->parentOnly) {
        if (u.what != W::kChoose) return no(Use::Why::kNone);
        guestTerm() = {};
        return trade->use(about(W::kEnd, u.ref));
    }
    const Because why(*this, "el amigo de visita");
    if (term) {
        if (u.what == W::kChoose) return guestChooses(u, busy);
        if (u.what != W::kOpen && u.what != W::kHacked) return;
        if (u.what == W::kHacked && x_.hacked.insert(u.ref).second) log("  " + name(u.ref) + ": pirateado por el amigo");
        const bool script = hasActivate(u.ref);
        if (script && busy) return no(Use::Why::kBusy);
        guestTerm() = {};
        guestActs_ = u.ref;
        script ? activate(u.ref) : defaultActivate(u.ref);
        guestActs_ = 0;
        if (!guestTerm().ref) no(Use::Why::kNone);  // su guion no lo enciende
        else if (!guestTerm().base) guestTerm() = {}, no(Use::Why::kLocked);
        return;
    }
    const uint32_t lock = lockRef(u.ref);
    if (u.what == W::kUnlocked) {
        RefState* k = ref(lock);
        if (k->locked && u.value) k->locked = false, tellLock(lock), log("  " + name(lock) + ": el amigo la abre con su llave");
        else if (k->locked && k->lockDiff < 255) unlock(lock);
        else tellLock(lock);
        return;
    }
    if (u.what != W::kDoor && u.what != W::kOpen) return;
    // La llave que tiene el anfitrión también vale
    if (RefState* k = ref(lock); k->locked) {
        if (!k->lockKey || hooks_.actors->itemCount(P, k->lockKey) <= 0) {
            if (u.what == W::kOpen) return no(Use::Why::kLocked, k->lockDiff);
            tellLock(lock);  // la creía abierta
            return trade->doorChanged(u.ref, s->open);
        }
        k->locked = false;
        log("  " + name(lock) + ": el amigo la abre con la llave del jugador");
    }
    if (u.what == W::kOpen) tellLock(lock);
    if (s->teleport) return;
    const bool open = u.what == W::kOpen || u.value;
    const bool script = hasActivate(u.ref);
    if (s->open != open && script && !busy) {
        guestActs_ = u.ref;
        activate(u.ref);
        guestActs_ = 0;
    } else if (s->open != open && !script) {
        activateChildren(u.ref);
        setOpen(u.ref, open);
    } else if (s->open != open) {
        asBusy(u.ref);
    }
    // Con guion, el invitado espera a saber qué ha pasado
    if (const RefState* now = ref(u.ref); now && (script || now->open != open)) trade->doorChanged(u.ref, now->open);
}

void GameWorld::guestScreen(Use::View view, uint32_t from, uint8_t line) {
    MessageBox m;
    std::vector<TermItem> all;
    if (!readTerminal(guestTerm().base, m, all)) {
        trade->use(about(Use::What::kEnd, guestTerm().ref));
        guestTerm() = {};
        return;
    }
    Use u = about(Use::What::kScreen, guestTerm().ref);
    u.form = guestTerm().base, u.view = view, u.from = from, u.line = line;
    u.deeper = !guestTerm().path.empty();
    for (const TermItem& it : all)
        if (u.options.size() < f3net::kMaxOptions && evalConditions(it.conditions, guestTerm().ref, P, rt_)) u.options.push_back(it.index);
    trade->use(u);
}

// Lo mismo que pressButton con un ordenador, pero el menú lo ve el invitado
void GameWorld::guestChooses(const Use& u, bool busy) {
    using W = Use::What;
    auto end = [&] {
        trade->use(about(W::kEnd, u.ref));
        guestTerm() = {};
    };
    if (u.value == Use::kExit) {
        if (guestTerm().ref == u.ref) guestTerm() = {};
        return;
    }
    if (guestTerm().ref != u.ref || guestTerm().base != u.form) return end();
    if (u.value == Use::kAgain) return guestScreen(Use::View::kMenu);
    auto back = [&] {
        if (guestTerm().path.empty()) return end();
        guestTerm().base = guestTerm().path.back();
        guestTerm().path.pop_back();
        guestScreen(Use::View::kMenu);
    };
    if (u.value == Use::kBack) return back();
    MessageBox m;
    std::vector<TermItem> all;
    // Mientras elegía, esa opción puede haber desaparecido
    if (!readTerminal(u.form, m, all) || u.value >= all.size() || !evalConditions(all[u.value].conditions, u.ref, P, rt_)) return guestScreen(Use::View::kMenu);
    const TermItem& it = all[u.value];
    if (!it.script.empty()) {
        if (busy) return asBusy(u.ref);
        termBack_ = guestTold_ = false;
        guestActs_ = u.ref;
        rt_.runResultScript(it.script, u.ref, "terminal " + name(u.form) + " (" + it.text + "), el amigo");
        guestActs_ = 0;
        if (std::exchange(termBack_, false)) return back();
        if (menuOpen() || guestTold_) return end();  // el guion pregunta algo
    }
    if (it.note && it.flags & 1) hooks_.actors->addNote(it.note);  // la misión es de esta partida
    if (it.submenu) {
        guestTerm().path.push_back(u.form);
        guestTerm().base = it.submenu;
        return guestScreen(Use::View::kMenu);
    }
    guestScreen(!noteText(it.note).empty() ? Use::View::kNote : it.result.size() > kLongText ? Use::View::kPage
                : it.result.empty() ? Use::View::kMenu : Use::View::kResult, u.form, it.index);
}

void GameWorld::asBusy(uint32_t id) {
    Use n = about(Use::What::kNo, id);
    n.why = Use::Why::kBusy;
    trade->use(n);
}

}  // namespace f3
