// Marcar fallos con el láser de depuración: a qué apunta el rayo, y apuntarlo en un fichero para corregirlo después.
//
// Solo lo tiene quien haya puesto su clave en las gafas (la página PORT DEV de la pausa). La clave es un fichero,
// port_dev.txt, con 64 cifras hexadecimales (tools/clave_port_dev.py): se deja en Android/data/io.f3quest/files y al arrancar
// pasa a la carpeta privada. No va en el APK ni en el repositorio. Aquí solo abre la página; que quien la tiene es quien dice
// ser lo mira el servidor. Con la clave puesta, el modo empieza apagado en cada arranque (HelpSignal::devMode): hasta encenderlo en esa página no hay
// láser, ni marcas, ni nada de esto.
//
// Cada sesión con marcas es una carpeta, marks/<fecha>, con marks.jsonl (una línea por marca) y una foto de cada una. Borrar
// una marca añade otra línea que lo dice: lo ya escrito no se toca. No se envía nada a ningún sitio.
#pragma once
#include <cstdint>
#include <functional>
#include <future>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "data/dds.h"
#include "world/cell.h"
#include "world/fx.h"

namespace f3 {

// Lo que se mueve de una colocación en este momento; nullptr: como en su modelo
struct PickPose {
    const std::vector<std::vector<float>>* bones = nullptr;  // por forma: 3 filas de 4 por hueso, como el shader
    const std::vector<NifXform>* pieces = nullptr;           // por forma: puertas
    const std::vector<FxShapeState>* fx = nullptr;           // por forma: piezas animadas y escondidas
};

struct RayPick {
    int placement = -1, shape = -1;
    float dist = 0;                             // al empezar, el alcance
    std::vector<std::pair<int, int>> through;   // haces, brillos y sombras pintadas que cruza antes de llegar
};

// La forma más cercana que toca el rayo (dir normalizada) a menos de pick.dist. Lo que solo es luz no lo para: queda en
// through, y solo es lo señalado si detrás no hay nada. false: nada más cerca, y pick queda como estaba
bool pickScene(const CellScene& scene, const float origin[3], const float dir[3], const std::function<PickPose(int placement)>& pose,
               RayPick& pick);

struct BugMark {
    // Dónde se ha marcado y con qué
    std::string version, mode, place, clock;
    float player[3] = {0, 0, 0}, origin[3] = {0, 0, 0}, dir[3] = {0, 0, 0};
    // Qué se señala. hit: false si no hay nada delante (un muro invisible, algo que falta)
    bool hit = false, terrain = false, actor = false;
    float point[3] = {0, 0, 0}, dist = 0;
    uint32_t ref = 0, base = 0;
    std::string baseName, baseType, model, texture, shapeName;
    int shape = -1, shapes = 0, look = 0;
    float at[3] = {0, 0, 0}, rows[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};  // sitio, giro y tamaño
    bool alphaTest = false, alphaBlend = false, doubleSided = false, mirrored = false;
    std::vector<std::string> through;
};

// Lo que se sabe de la colocación señalada
void describe(const CellScene& scene, const EsmFile* esm, const RayPick& pick, BugMark& mark);
// En una línea, para el registro
std::string markText(const BugMark& mark);

class BugMarks {
public:
    BugMarks() = default;
    ~BugMarks() { wait(); }
    BugMarks(const BugMarks&) = delete;
    BugMarks& operator=(const BugMarks&) = delete;

    // Pasa la clave de shared a own, si la han dejado ahí, y mira si la hay. Las marcas irán a shared/marks
    bool unlock(const std::string& own, const std::string& shared);
    bool dev() const { return dev_; }

    static const std::vector<std::string>& kinds();
    const std::string& kind() const { return kinds()[kind_]; }
    void nextKind() { kind_ = (kind_ + 1) % kinds().size(); }

    int add(const BugMark& mark);                  // su número, desde 1; 0: no se ha podido escribir
    void photo(int number, const Image& picture);  // en otro hilo
    int undo();                                    // borra la última; su número, 0 si no queda ninguna
    // De visita en la partida de quien ha enviado un Live Report: cómo está allí lo de esa marca, y un fichero con su registro
    bool there(int number, const std::string& text);
    bool keep(const std::string& name, const std::string& text);
    const std::string& key() const { return key_; }  // la clave: solo para el servidor
    int count() const { return int(marks_.size()); }
    int last() const { return marks_.empty() ? 0 : marks_.back().first; }
    std::string lastText() const { return marks_.empty() ? "" : marks_.back().second; }
    const std::string& folder() const { return folder_; }  // vacía hasta la primera
    void wait();                                   // a que acaben las fotos

private:
    bool begin();
    bool write(const std::string& line);
    std::string picturePath(int number) const;
    bool dev_ = false;
    size_t kind_ = 0;
    std::string root_, folder_, key_;
    int next_ = 1;
    std::vector<std::pair<int, std::string>> marks_;  // número y qué es
    std::map<int, std::future<void>> saving_;
};

}  // namespace f3
