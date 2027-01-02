// F3Quest: parte VR nativa para Meta Quest (OpenXR + OpenGL ES 3).
// Carga una celda de los ficheros del usuario y la pinta a escala real.
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <android/asset_manager.h>
#include <android_native_app_glue.h>
#include <jni.h>
#include <unistd.h>

#define XR_USE_PLATFORM_ANDROID
#define XR_USE_GRAPHICS_API_OPENGL_ES
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include <atomic>
#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <cctype>
#include <cstring>
#include <map>
#include <strings.h>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "log.h"

// Los pone tools/build_apk.py
#ifndef F3_COMMIT
#define F3_COMMIT "desconocido"
#endif
#ifndef F3_VERSION
#define F3_VERSION "?"
#endif

#include "audio_android.h"
#include "data/bsa.h"
#include "data/dds.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "world/occlusion.h"
#include "world/origami.h"
#include "world/report.h"
#include "vertibird_vr.h"
#include "world_radio.h"
#include "world/whale.h"
#include "world/wanderer.h"
#include "world/actor.h"
#include "world/cell.h"
#include "world/exposure.h"
#include "world/character.h"
#include "world/combat.h"
#include "world/menu_buttons.h"
#include "world/export_pc.h"
#include "world/game_world.h"
#include "world/collision.h"
#include "world/eye_height.h"
#include "world/destruction.h"
#include "world/door_anim.h"
#include "world/esm_text.h"
#include "world/facegen.h"
#include "world/idle.h"
#include "world/import_pc.h"
#include "world/bug_marks.h"
#include "world/loose.h"
#include "world/vr_hands.h"
#include "world/head_look.h"
#include "world/text_depth.h"
#include "world/title_saves.h"
#include "video_vr.h"
#include "title_menu_vr.h"
#include "load_screen_vr.h"
#include "world/player_body.h"
#include "world/player_move.h"
#include "world/step_ease.h"
#include "world/stick_clicks.h"
#include "extra_refs.h"
#include "frustum.h"
#include "space_warp.h"
#include "save_picture.h"
#include "stereo.h"
#include "scope_gl.h"
#include "world/render_scale.h"
#include "world/far_test.h"
#include "world/stereo_math.h"
#include "world/draw_lists.h"
#include "gpu_shape.h"
#include "texture_gl.h"
#include "display_rate.h"
#include "thermal.h"
#include "world/light_flicker.h"
#include "bones_gl.h"
#include "burst_gl.h"
#include "indoor_water.h"
#include "soft_gl.h"
#include "combat_vr.h"
#include "compass_vr.h"
#include "hand_hints_vr.h"
#include "pointer_vr.h"
#include "game_vr.h"
#include "hand_input.h"
#include "pipboy.h"
#include "race_menu.h"
#include "relay_android.h"
#include "remote_player.h"
#include "world/friend_body.h"
#include "world/help_signal.h"
#include "face_anim_vr.h"
#include "exterior_gl.h"
#include "world/new_year.h"
#include "world/new_year_decor.h"

#define LOGI(...) F3LOG(ANDROID_LOG_INFO, __VA_ARGS__)
#define LOGE(...) F3LOG(ANDROID_LOG_ERROR, __VA_ARGS__)

namespace {

constexpr float kUnitsPerMeter = 70.0f;  // 1 unidad del juego ≈ 1,43 cm

// ---------------------------------------------------------------- matemáticas (columnas, como GL)
struct Mat4 {
    float m[16];
    static Mat4 identity() {
        Mat4 r{};
        r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1;
        return r;
    }
    Mat4 operator*(const Mat4& b) const {
        Mat4 r{};
        for (int c = 0; c < 4; ++c)
            for (int rr = 0; rr < 4; ++rr) {
                float s = 0;
                for (int k = 0; k < 4; ++k) s += m[k * 4 + rr] * b.m[c * 4 + k];
                r.m[c * 4 + rr] = s;
            }
        return r;
    }
};

Mat4 fromArray(const float* a) {
    Mat4 r;
    std::memcpy(r.m, a, sizeof(r.m));
    return r;
}

Mat4 projection(const XrFovf& fov, float nearZ, float farZ) {
    float l = std::tan(fov.angleLeft), r = std::tan(fov.angleRight);
    float d = std::tan(fov.angleDown), u = std::tan(fov.angleUp);
    float w = r - l, h = u - d;
    Mat4 p{};
    p.m[0] = 2 / w;
    p.m[5] = 2 / h;
    p.m[8] = (r + l) / w;
    p.m[9] = (u + d) / h;
    p.m[10] = -(farZ + nearZ) / (farZ - nearZ);
    p.m[11] = -1;
    p.m[14] = -(2 * farZ * nearZ) / (farZ - nearZ);
    return p;
}

// Inversa de una pose rígida (rotación + traslación) -> matriz de vista
Mat4 viewFromPose(const XrPosef& pose) {
    float x = pose.orientation.x, y = pose.orientation.y, z = pose.orientation.z, w = pose.orientation.w;
    float r[9] = {1 - 2 * (y * y + z * z), 2 * (x * y + w * z),     2 * (x * z - w * y),
                  2 * (x * y - w * z),     1 - 2 * (x * x + z * z), 2 * (y * z + w * x),
                  2 * (x * z + w * y),     2 * (y * z - w * x),     1 - 2 * (x * x + y * y)};
    // r está en columnas: r[c*3+row] = R(row, c). La vista es R^T y -R^T t.
    Mat4 v = Mat4::identity();
    for (int c = 0; c < 3; ++c)
        for (int row = 0; row < 3; ++row) v.m[c * 4 + row] = r[row * 3 + c];
    const XrVector3f& t = pose.position;
    for (int row = 0; row < 3; ++row)
        v.m[12 + row] = -(v.m[0 * 4 + row] * t.x + v.m[1 * 4 + row] * t.y + v.m[2 * 4 + row] * t.z);
    return v;
}

float yawOf(const XrQuaternionf& q) {
    // Giro alrededor del eje Y de OpenXR (hacia dónde mira la cabeza en horizontal)
    float fx = -2 * (q.x * q.z + q.w * q.y);
    float fz = -(1 - 2 * (q.x * q.x + q.y * q.y));
    return std::atan2(-fx, -fz);
}

// ---------------------------------------------------------------- shaders
const char* kVs = R"(#version 300 es
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNrm;
layout(location=2) in vec2 aUv;
layout(location=3) in vec4 aCol;
layout(location=4) in vec4 aBone;    // índices de hueso (bytes sin normalizar)
layout(location=5) in vec4 aWeight;  // pesos (bytes normalizados)
uniform int uSkinned;      // 1: personaje animado, la posición está en espacio de la malla
//BONES  uBones: 3 filas (rotación·escala | traslación) por hueso, hasta 64 huesos (bones_gl.h)
uniform mat4 uMvp;         // modelo -> recorte
uniform mat4 uModel;       // modelo -> mundo del juego
uniform vec3 uEye;         // ojo en el mundo del juego (para la niebla)
//FXVS
//RELIEFVS
out highp float vDist;
out vec4 vCol;
out highp vec3 vWorld;     // la luz se calcula por píxel (kFs)
out vec3 vNrm;
void main() {
    vUv = fxUv(aUv);
    vCol = aCol;
    vec3 pos = aPos;
    vec3 nrm = aNrm;
#ifdef RELIEF
    vec3 tangent = aTan.xyz;
#endif
    if (uSkinned == 1) {
        // Los 4 pesos más fuertes no suman 1: se normalizan (igual que la comprobación de f3info)
        float tw = aWeight.x + aWeight.y + aWeight.z + aWeight.w;
        vec4 wt = tw > 0.0 ? aWeight / tw : vec4(1.0, 0.0, 0.0, 0.0);
        vec4 r0 = vec4(0.0), r1 = vec4(0.0), r2 = vec4(0.0);
        for (int k = 0; k < 4; ++k) {
            int b = int(aBone[k]) * 3;
            r0 += uBones[b] * wt[k];
            r1 += uBones[b + 1] * wt[k];
            r2 += uBones[b + 2] * wt[k];
        }
        vec4 p4 = vec4(aPos, 1.0);
        pos = vec3(dot(r0, p4), dot(r1, p4), dot(r2, p4));
        nrm = vec3(dot(r0.xyz, aNrm), dot(r1.xyz, aNrm), dot(r2.xyz, aNrm));
#ifdef RELIEF
        tangent = vec3(dot(r0.xyz, aTan.xyz), dot(r1.xyz, aTan.xyz), dot(r2.xyz, aTan.xyz));
#endif
    }
    vec3 w = (uModel * vec4(pos, 1.0)).xyz;
    vWorld = w;
    vNrm = mat3(uModel) * nrm;
    vDist = length(w - EYE_OF(uEye));
#ifdef RELIEF
    vTan = vec4(mat3(uModel) * tangent, aTan.w);
    vToEye = EYE_OF(uEye) - w;
#endif
    vFall = fxFall(mat3(uModel) * nrm, EYE_OF(uEye) - w);
    gl_Position = TO_EYE(uMvp * vec4(pos, 1.0));
})";

const char* kFs = R"(#version 300 es
precision mediump float;
//FXFS
//RELIEFFS
in vec4 vCol;
in highp vec3 vWorld;
in vec3 vNrm;
in highp float vDist;
uniform sampler2D uTex;
uniform vec3 uFogColor;
uniform highp vec3 uFog;         // cerca, lejos (lejos <= cerca: sin niebla), potencia
// Luz de la celda, en gamma (byte/255) como la suma el juego. Misma fórmula que pixelLight en src/world/lighting.h
uniform vec3 uAmbient;
uniform vec3 uDirColor;
uniform vec3 uDirVec;      // hacia la luz
uniform int uLightCount;
uniform highp vec3 uLightPos[8];
uniform vec3 uLightColor[8];
uniform highp float uLightRadius[8];
uniform float uExposureG;  // exposición automática (world/exposure.h), ya pasada a gamma: multiplica a la suma
//SPOTIN
vec3 cellLight(vec3 emissive) {
    vec3 n = normalize(vNrm);
#ifdef RELIEF
    if (uHasRelief == 1) {
        reliefAt(n, vDist);
        n = rBump;
        shineFrom(uDirVec, uDirColor, 1.0);
    }
#endif
    vec3 lit = uAmbient + uDirColor * max(dot(n, uDirVec), 0.0) + emissive;
    for (int i = 0; i < 8; ++i) {
        if (i >= uLightCount) break;
        highp vec3 d = uLightPos[i] - vWorld;
        highp float d2 = dot(d, d);
        float att = 1.0 - float(d2 / (uLightRadius[i] * uLightRadius[i]));
        if (att <= 0.0) continue;
        vec3 l = vec3(d / (sqrt(d2) + 1e-4));
#ifdef RELIEF
        if (uHasRelief == 1) shineFrom(l, uLightColor[i], att);
#endif
        float nl = dot(n, l);
        if (nl <= 0.0) continue;
        lit += uLightColor[i] * att * nl;
    }
    lit += spotLight(n);
    lit *= uExposureG;
    // Tope suave por encima de 1 (kLightMax = 1,6) y a lineal
    vec3 over = max(lit - 1.0, 0.0);
    lit = min(max(lit, 0.0), vec3(1.0)) + 0.6 * (1.0 - exp(-over / 0.6));
    return pow(lit, vec3(2.2));
}
uniform int uAdditive;     // 1, suma luz: la niebla la apaga en vez de teñirla. 2, multiplica lo de detrás (sombras)
// Imagen de la celda (IMGS): saturación, centro del contraste, contraste, brillo; y el tinte (rgb y cuánto)
uniform vec4 uCine;
uniform vec4 uCellTint;
uniform int uOutdoors;     // 1: el ajuste de la imagen es el del tiempo que hace, y va después de la niebla
//GRADE
vec3 graded(vec3 c) {
    c *= uCine.w;
    float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
    c = mix(vec3(l), c, uCine.x);
    if (uAdditive == 0) c = max(mix(vec3(uCine.y), c, uCine.z), 0.0);
    return mix(c, l * uCellTint.rgb, uCellTint.a);
}
vec3 fogged(vec3 c) {
    if (uAdditive != 2 && uOutdoors == 0) c = graded(c);
    highp float f = uFog.y <= uFog.x ? 0.0 : 1.0 - pow(clamp((uFog.y - vDist) / (uFog.y - uFog.x), 0.0, 1.0), uFog.z);  // fogFactor() en lighting.h
    c = uAdditive == 1 ? c * (1.0 - f) : mix(c, uAdditive == 2 ? vec3(1.0) : uFogColor, f);
    return uOutdoors == 1 && uAdditive != 2 ? grade(c, uAdditive == 1 ? 0.0 : 1.0) : c;
}
uniform int uHasTex;
uniform int uUnlit;
uniform float uAlphaRef;   // < 0: sin recorte por alfa
uniform float uAlphaTop;   // > 0: solo lo que quede por debajo (los bordes del pelo)
uniform float uMatAlpha;
uniform vec3 uEmissive;
uniform sampler2D uGlow;   // mapa de brillo: qué parte de la forma emite su luz propia
uniform int uHasGlow;
out vec4 oColor;
void main() {
    vec4 c = uHasTex == 1 ? texture(uTex, vUv) : vec4(1.0);
    c *= uSurface >= 1 ? vec4(pow(vCol.rgb, vec3(2.2)), vCol.a) : vCol;  // color de vértice (blanco si no tiene)
    c.a *= uMatAlpha * vFall;
    if (c.a < uAlphaRef || (uAlphaTop > 0.0 && c.a >= uAlphaTop) || magicHole()) discard;
    if (uUnlit == 1) {         // brillos, conos de luz, pantallas: sin iluminación
        c.rgb *= uFxColor;
        if (uSurface >= 1) c.a = fxAlpha(c.a, c.rgb, uAdditive == 1 || uSurface == 2);
        oColor = vec4(fogged(magicOver(c.rgb)), c.a);
        return;
    }
    if (uHasTex == 0) c.rgb *= 0.6;
    vec3 emissive = uEmissive;
    if (uHasGlow == 1) emissive *= pow(texture(uGlow, vUv).rgb, vec3(1.0 / 2.2));  // las luces se suman en gamma
    vec3 lit = cellLight(emissive);
#ifdef RELIEF
    if (uHasRelief == 1) c.rgb = steelAt(c.rgb);
#endif
    c.rgb *= lit;
#ifdef RELIEF
    if (uHasRelief == 1) c.rgb = rDetail * c.rgb, c.rgb = addShine(c.rgb, min(shineSum() * uExposureG, vec3(1.0)) + mirrored(lit));
#endif
    oColor = vec4(fogged(magicOver(c.rgb)), c.a);
})";

// Factores de mezcla de NiAlphaProperty -> GL
GLenum blendFactor(uint8_t f) {
    static const GLenum t[] = {GL_ONE, GL_ZERO, GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR, GL_DST_COLOR,
                               GL_ONE_MINUS_DST_COLOR, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA,
                               GL_ONE_MINUS_DST_ALPHA, GL_SRC_ALPHA_SATURATE};
    return f < 11 ? t[f] : GL_ONE;
}

GLuint compile(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        LOGE("shader: %s", log);
    }
    return s;
}

// ---------------------------------------------------------------- estado
struct Loaded {
    f3::CellScene scene;
    std::vector<f3::Image> images;  // en el mismo orden que scene.textures
    f3::CollisionWorld collision;
    f3::Occlusion occlusion;        // lo que tapan las paredes y las puertas cerradas
    std::vector<f3::WaterSurface> water;  // vacía en cuanto está en la GPU
    bool hasSpawnOverride = false;  // al entrar por una puerta: donde dice la puerta, no el marcador de la celda
    float spawnPos[3] = {0, 0, 0};
    float spawnYaw = 0;
    std::string exteriorStart;      // "@Mundo x y": empezar en el exterior en vez de en una celda interior
    std::string error;
};

struct Swapchain {
    XrSwapchain handle = XR_NULL_HANDLE;
    GLenum format = 0;
    int32_t width = 0, height = 0;
    float scale = 1;  // qué parte de la grande mide de lado
    std::vector<XrSwapchainImageOpenGLESKHR> images;
};

struct App {
    android_app* android = nullptr;
    JNIEnv* env = nullptr;
    bool resumed = false;

    // EGL
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLContext context = EGL_NO_CONTEXT;
    EGLSurface surface = EGL_NO_SURFACE;
    EGLConfig config = nullptr;

    // OpenXR
    XrInstance instance = XR_NULL_HANDLE;
    XrSystemId system = XR_NULL_SYSTEM_ID;
    XrSession session = XR_NULL_HANDLE;
    XrSpace space = XR_NULL_HANDLE;
    XrSessionState state = XR_SESSION_STATE_UNKNOWN;
    bool running = false;
    f3x::SavePicture savePicture;
    f3x::SavePicture markPicture{800, 600};  // la de cada marca del láser de depuración
    Swapchain swapchain;  // la de los dos ojos: una capa cada uno
    std::vector<Swapchain> smaller;  // con SpaceWarp y la gráfica justa, una de cada tamaño (RenderScale::kWhole). Vacío: no se baja
    float fixedScale = 0;  // para probar: el fichero resolucion_80 la deja al 80 % con SpaceWarp
    int activeRenderMode = f3::GameOptions::Custom;
    DisplayRate rate;
    Thermal thermal;
    f3::HeatGuard heat;
    int heatRead = 0;
    f3::RenderScale renderScale;
    std::pair<const void*, uint32_t> scalePlace{};  // el sitio para el que va: la celda, o el mundo de fuera
    f3::FarTest farTest;
    int samples = 0;            // el suavizado y el trozo de la última imagen, para el registro
    float scaleSum = 0, scaleMin = 1;
    int scaleFrames = 0;
    std::vector<XrViewConfigurationView> viewConfigs;
    XrActionSet actionSet = XR_NULL_HANDLE;
    // Controles casi como en Fallout 3 de consola (ver README): stick izq. andar (su clic, agacharse), stick der. girar
    // (su clic, correr o andar), A activar, B saltar, Y Pip-Boy (al revés que en la consola: a la derecha se salta
    // mejor), gatillo derecho disparar
    XrAction jumpAction = XR_NULL_HANDLE, fireAction = XR_NULL_HANDLE;
    // Clics de los sticks: el izquierdo agacha (como en la consola), el derecho corre o anda (src/world/stick_clicks.h)
    XrAction crouchAction = XR_NULL_HANDLE, runAction = XR_NULL_HANDLE;
    f3::StickClicks clicks;
    float holsterWait = 0;  // lo que lleva el arma en la mano sin que se haya dicho cómo se guarda
    XrAction vatsAction = XR_NULL_HANDLE;    // V.A.T.S.: gatillo izquierdo
    bool vatsHeld = false;
    bool fireSpent = false, vatsSpent = false;  // apretados desde un menú
    float rightStick[2] = {0, 0}, leftStick[2] = {0, 0};
    XrAction moveAction = XR_NULL_HANDLE, turnAction = XR_NULL_HANDLE, useAction = XR_NULL_HANDLE,
             hapticAction = XR_NULL_HANDLE;
    XrPath rightHand = XR_NULL_PATH;
    // Puntero láser de depuración (con la clave de Port Dev, también dentro: world/bug_marks.h): pose del mando derecho.
    // El gatillo derecho marca (updatePlayer)
    XrAction aimAction = XR_NULL_HANDLE;
    XrSpace aimSpace = XR_NULL_HANDLE;
    bool pointerOn = false;  // apagado al empezar; se enciende y apaga manteniendo los dos sticks pulsados 3 s
    bool triggerDown = false, triggerMarks = false;  // gatillo derecho apretado, y esa pulsación es para marcar
    bool markPressed = false;                        // recién apretado para marcar
    f3::BugMarks marks;
    unsigned marked = 0;                             // las del registro
    int playerLogs = 0;                              // registros recibidos en visitas de Live Report
    std::vector<int> markPhotos;                     // marcas que esperan su foto
    int markTaken = 0;                               // la de la foto que está en camino
    struct Laser {
        bool on = false;
        float from[3] = {0, 0, 0}, dir[3] = {0, 0, 1};
        f3::RayPick pick;
        enum { kNothing, kOutside, kRoom, kExtra } where = kNothing;
        const void* batch = nullptr;  // kExtra: su tanda, que puede no estar ya al pintar
        GLuint vao = 0, vbo = 0;
    } laser;

    // Mundo
    GLuint program = 0;
    GLint uMvp = -1, uModel = -1, uTex = -1, uHasTex = -1, uUnlit = -1, uAlphaRef = -1, uAlphaTop = -1, uMatAlpha = -1, uEmissive = -1, uGlow = -1, uHasGlow = -1, uRelief = -1, uHasRelief = -1, uGloss = -1;
    GLint uSkinned = -1;
    GLint uEye = -1, uFogColor = -1, uFog = -1, uAdditive = -1, uCine = -1, uCellTint = -1, uOutdoors = -1, uGrade = -1, uGradeOff = -1, uExposureG = -1;
    // Exposición automática de los interiores y brillo de lo que emite luz (de la IMGS de la celda). Se mide cada
    // kExposureEvery fotogramas con unos rayos (world/exposure.h), el mismo valor para los dos ojos. Se quita con un
    // fichero "sin_exposicion" en Android/data/io.f3quest/files
    f3::AutoExposure exposure;
    bool exposureOff = false;
    PointerVr menuRay;                               // láser de los menús, sin mandos
    bool menuRayOn = false;                          // hay un menú que señalar
    HandHintsVr handHints;                           // pistas de los gestos, sin mandos
    CompassVr compass;                               // brújula del visor (world/compass.h: sitio y tamaño)
    int exposureFrame = 0;
    // Luz del Pip-Boy (Y mantenido): la LIGH del juego, en la muñeca. Encendida hasta que se apaga o se sale de la partida
    bool pipLight = false;
    f3::PointLight pipLamp{};       // radius 0: aún sin leer
    float pipLampAt[3] = {0, 0, 0};  // la muñeca, este fotograma
    // Alumbra como una linterna, hacia donde apunta la mano izquierda (world/spot.h)
    f3::SpotLight pipSpot;
    bool pipSpotOn = false;
    fxgl::IndoorWater indoorWater;
    fxgl::LampUniforms lampUniforms;
    fxgl::SpotUniforms spotUniforms;  // las lámparas del juego, en el modo Quality
    float frameDt = 0;
    float exposureDt = 0, emissiveMult = 1, imgTarget = 0, imgAdapt = 0.3f;
    // Imagen de la celda interior (IMGS: la XCIM de la celda o la de SetCellImageSpace)
    std::map<std::string, uint32_t> cellImageSpace;  // EditorID de la celda en minúsculas -> IMGS
    std::string gradeCell;
    mutable fxgl::MirrorUniforms mirrorUniforms;  // recuerda lo último que mandó
    std::vector<std::pair<float, size_t>> nearLights;  // de lightsNear
    uint32_t gradeImgs = ~0u;
    float imgCine[4] = {1, 0.5f, 1, 1}, imgGrade[4] = {1, 1, 1, 0};
    GLint uAmbient = -1, uDirColor = -1, uDirVec = -1, uLightCount = -1, uLightPos = -1, uLightColor = -1, uLightRadius = -1;
    std::vector<std::vector<GpuShape>> models;
    std::vector<GLuint> textures;
    std::unique_ptr<Loaded> loaded;
    // Datos del juego: se abren una vez y se reutilizan al cambiar de celda (solo los toca el hilo de carga)
    std::shared_ptr<f3::EsmFile> esm;
    std::shared_ptr<f3::GameData> gameData;
    std::atomic<int> loaders{0};  // hilos de carga que aún usan esto (loadCellAsync)
    std::atomic<bool> loadDone{false};
    size_t uploadedTextures = 0, uploadedModels = 0;
    bool ready = false;

    // Jugador (unidades del juego, Z arriba)
    float player[3] = {0, 0, 0};
    float playerYaw = 0;  // radianes alrededor de Z
    bool snapTurn = false;
    // Altura de los ojos (src/world/eye_height.h): heightOffset (unidades del juego) se suma a todo lo que viene de las gafas
    // para que, erguido (en el sofá o de pie), los ojos queden a la altura de los del personaje
    bool seated = false;
    f3::EyeHeight eyes;
    XrTime recenterAt = 0;  // cuándo cambia el espacio al centrar la vista: antes, la altura medida es la vieja
    float heightOffset = 0;
    bool snapLatched = false;
    float velZ = 0;
    bool jetpack = false, debugVisit = false;    // Port Dev: puede volar; y está en la visita de un Live Report
    f3::FlyState fly;
    VertibirdView vertibird;
    struct {
        f3::RadioLine line;
        f3::CabinRadio& desk = line.cabin;  // la pantalla del Vertibird; line.pip, la del Pip-Boy
        WorldRadio air;
        f3::MenuHits hits;
        f3::MenuHit over;
        vrtext::Canvas canvas;
        bool hovered = false, pointed = false, visit = false, up = false, painted = false;  // pointed: el rayo cae en la pantalla
        float ask = 0;
        int heard = 0;
    } radio;  // la de internet: en el Vertibird y en el Pip-Boy
    f3::HandFlight handFlight;  // despegar y aterrizar con las dos palmas
    bool updateTold = false;  // el aviso de versión nueva, en el título
    double updateAsk = 0;
    bool onGround = false;   // pisa suelo (se puede saltar)
    bool jumpHeld = false, jumpPressed = false;  // B: apretado, y recién apretado en este fotograma con el juego delante
    f3::StepEase stepEase;   // subir y bajar escalones sin saltos de la vista: player[2] es la altura que se enseña; la de los pies, stepEase.feet()
    f3::PlayerMove gait;     // andar y correr según el stick y clicks.run (src/world/player_move.h)
    bool gaitSettings = false;                   // ya con los GMST del ESM
    bool tooHeavy = false, heavySaid = false;    // lleva demasiado peso para correr; ya se ha avisado
    float weightCheck = 0;
    // Agacharse: el botón baja la vista lo que baja la cabeza agachada en el juego; el cuerpo se agacha al ver los
    // ojos más bajos (igual que si el jugador se agacha de verdad)
    // Sentado en un mueble de la partida: quieto en el asiento (sin gravedad, que lo subiría al asiento o a la mesa)
    // y con la vista a la altura de alguien sentado. Se levanta al mover el stick.
    bool sittingDown = false;
    bool standPressed = false;  // B, sentado
    // Sentado, el stick solo levanta si se suelta primero (el que traía de elegir en un menú no cuenta) y luego se
    // empuja a fondo un rato: rozarlo levantaba sin querer en mitad del examen
    bool standArmed = false;
    float standHold = 0;
    float squat = 0;        // lo agachado que va: 0 de pie, 1 del todo (con los mandos, una cosa u otra)
    bool grabNear = false;  // junto a la mano derecha hay algo que coger
    float grabNearWait = 0;
    float crouchView = 0;   // unidades del juego que se baja la vista ahora
    float poseDrop = 0;     // de ellas, por estar agachado o sentado en un mueble (suavizado); el resto es la talla
    float viewScale = 1;    // talla del personaje (niño, bebé), suavizada
    // Postura del asiento (SeatClips::pose): la pedida, la que tiene el cuerpo, y si falta poner los ojos en su sitio
    std::string seatKf, seatLoaded;
    bool seatPlace = false;
    float moveVel[2] = {0, 0};  // velocidad del stick en el último fotograma (unidades/s), para las piernas
    // Agua (src/world/collision.h): nadar, bucear con la cabeza inclinada, el tipo de agua donde se está
    f3::SwimState swim;
    float headPitch = 0;      // radianes, + mirando arriba
    uint32_t waterType = 0;   // WATR bajo el jugador (0: sin agua)
    PipBoy pip;  // menú de muñeca
    // Partida nueva (android/game_vr): misiones, diálogo, subtítulos y mensajes. newGame: elegida en el selector.
    GameVr game;
    bool newGame = false;
    bool newOutside = false;  // saltándose el Refugio
    GameVrInput gameInput;
    // Sistemas de los otros hilos, enchufados al mundo (src/world/hooks.h): personaje (valores, inventario,
    // menús del Pip-Boy), combate (android/combat_vr) y editor de cara (android/race_menu). Se montan en cuanto
    // están el ESM y los BSA (systemsUp); combatScene: el combate ya tiene la celda interior actual.
    std::unique_ptr<f3::CharacterSystem> character;
    CombatVr combat;
    RaceMenuVr raceMenu;
    bool systemsUp = false, combatScene = false;
    bool fireHeld = false, reloadHeld = false;
    uint32_t equippedWeapon = 0;
    // El arma que se va a sacar: se leen y descomprimen sus texturas en otro hilo, para no perder fotogramas
    struct WeaponLoad {
        uint32_t weapon = 0;
        std::shared_ptr<f3::PlayerBody> from, body;  // el cuerpo de ahora, y su copia con el arma puesta
        std::vector<f3::Image> images;
        std::string why;
        bool ok = false;
        std::future<void> done;
        size_t up = 0;
        std::vector<GLuint> textures;
    };
    std::unique_ptr<WeaponLoad> weaponLoad;
    uint32_t weaponModel = 0;  // arma cuyo modelo lleva la mano (0: la de 10 mm con la que se monta el cuerpo)
    // Rendimiento: se escribe en el registro cada 5 s (ms de CPU por fotograma, intervalo entre fotogramas,
    // colocaciones pintadas y descartadas por ojo)
    struct Perf {
        double cpuMs = 0, maxCpuMs = 0, intervalMs = 0;
        int frames = 0;
        long drawn = 0, culled = 0;
        XrTime lastDisplay = 0;
        double windowStart = 0;
    } perf;
    // Lo mismo cada 10 s para el fichero de la sesión, con el peor fotograma, la GPU y lo que hay en marcha
    struct SessionPerf {
        double cpuMs = 0, maxCpuMs = 0, intervalMs = 0, worstMs = 0, start = 0;
        int frames = 0, late = 0;
        // En qué se va el fotograma: partida y físicas, posturas y efectos, qué tapan las paredes, pintar, y esperar a la
        // gráfica (que le devuelva la imagen donde pintar). Y objetos por ojo: pintados y tapados
        double simMs = 0, poseMs = 0, coverMs = 0, drawMs = 0, waitMs = 0, maxDrawMs = 0, maxWaitMs = 0;
        long drawn = 0, covered = 0, maxDrawn = 0, posed = 0;
        int halved = 0;  // con SpaceWarp
    } sessionPerf;
    f3::DrawLists drawLists;
    struct Blended {
        float far;
        size_t place;
        int shape;  // -1: todas las de esa colocación que no vayan solas (NifShape::alone)
    };
    std::vector<Blended> blendOrder;  // lo transparente, de lejos a cerca
    // Contadores del sistema (XR_META_performance_metrics), si los tiene: se leen una vez por segundo
    struct Metrics {
        struct Counter { XrPath path = XR_NULL_PATH; const char* label = ""; double sum = 0, max = 0; int n = 0; };
        PFN_xrQueryPerformanceMetricsCounterMETA query = nullptr;
        std::array<Counter, 8> counters;
        size_t count = 0;
        int gpu = -1;  // cuál es el de lo que tarda la gráfica
        double next = 0;
        bool on = false;
    } metrics;
    bool foveation = false, foveated = false;  // si la hay, y si está puesta
    XrFoveationProfileFB foveationOn = XR_NULL_HANDLE, foveationOff = XR_NULL_HANDLE;
    PFN_xrUpdateSwapchainFB updateSwapchain = nullptr;
    bool spaceWarp = false;  // las gafas tienen XR_FB_space_warp
    // Animaciones sueltas de los personajes, y la del jugador al nacer: su cámara manda sobre la posición
    VideoVr video;  // PlayBink e introducción: el mundo no se pinta mientras dura
    double sceneryFrom = 0;  // desde cuándo (reloj de la pantalla de carga) solo falta el horizonte; 0: no se espera. El mundo, parado
    LoadScreenVr loading;  // pantalla de carga: tapa el mundo hasta que se puede jugar (updateLoading)
    TitleMenuVr title;  // pantalla de título al abrir la app (title_menu_vr.h): el mundo no se pinta mientras está
    bool titleBack = false, titleMore = false;
    f3::GameOptions options;                    // menú Ajustes
    bool videoSkip = false;
    f3::IdlePlayer idles;
    f3::TextDepth textDepth;        // los carteles, delante de lo que tengan detrás
    f3::HeadLook headLook;          // cabezas que siguen a alguien (Look)
    float eyeWorld[3] = {0, 0, 0};  // los ojos del jugador en el mundo, en este fotograma
    float feetWorld[3] = {0, 0, 0};  // y sus pies: debajo de la cabeza. player es el centro de la zona de juego, que puede estar a metros
    std::shared_ptr<f3::NifModel> cameraSkeleton;  // esqueleto de primera persona (nodo Camera1st)
    struct Cine {
        bool on = false;
        float pos[3] = {0, 0, 0}, yaw = 0;  // marcador en el que está (último MoveTo del jugador)
        XrVector3f head{0, 0, 0};           // cabeza al empezar: lo que se mueva desde ahí se suma
        bool centered = false;              // se ha centrado la vista: las gafas miden desde otro sitio
        bool moved = false;                 // lo acaban de mover: la cámara cuenta desde el marcador nuevo
        f3::PlayerCamera camera;
    } cine;
    // Efectos de imagen en marcha (fundidos) y el cuadro que los pinta
    struct Effect { uint32_t imad; double start; f3::ImageEffect fx; float tint = 0; };  // tint: cuánto se tiñe (explosiones)
    std::vector<Effect> effects;
    GLuint fadeProgram = 0, fadeVao = 0;
    GLint fadeColor = -1;
    // Cámara que sigue la bala (setBulletView): encendida solo mientras se pinta
    bool bulletOn = false;
    int bulletShot = 0;
    XrVector3f bulletHead{0, 0, 0};  // la cabeza al empezar cada bala
    float bulletHeadYaw = 0, bulletFloor[3] = {0, 0, 0}, bulletYaw = 0;
    GLuint tunnelProgram = 0;
    GLint tunnelFov = -1, tunnelK = -1;
    bool headToPlayer = false;  // al aparecer: llevar la cabeza (no el centro de la zona de juego) al punto de inicio
    float talkTap = -1;             // a manos vacías con alguien delante: segundos con el gatillo derecho apretado (< 0: no es un toque)
    float talkHand[3] = {0, 0, 0};  // y dónde estaba la mano, desde los pies
    bool triggerUses = false;       // esta pulsación del gatillo derecho activa lo de delante; si no, dispara o pega
    bool fistShut[2] = {false, false};  // sin arma y con su gatillo apretado: puño cerrado
    bool useLatched = false, aDown = false, descending = false;
    bool useTaken = false;  // esta pulsación ya ha saltado un vídeo o elegido en un menú: no activa hasta soltarla
    int aimedDoor = -1;
    const f3::OrigamiSpot* aimedOrigami = nullptr;  // figura que se tiene delante: A lee su nota
    uint32_t aimedUsable = 0;  // objeto activable de la partida (el libro de CG01...) que se mira de cerca
    // Partida: tamaño del jugador (SetScale, 0,4 de bebé en CG01) y si anda como un bebé (SetPCToddler).
    // De bebé la vista baja a esa proporción de la altura de los ojos, se anda más despacio y no se pinta el cuerpo.
    float playerScale = 1;
    bool toddler = false;
    // Lo que se coge con la mano derecha (juguetes, botes...): lo que se mira de cerca o lo que toca la mano
    f3::LooseObjects loose;
    uint32_t aimedGrab = 0;
    bool gripWas = false;
    bool gripToggle = false;  // el agarre no ha cogido nada: guarda o saca el arma en el fotograma siguiente
    // Gestos con las manos (world/vr_hands): armas en el cuerpo, estimulante en el pecho y arma a dos manos
    f3::VrHands hands;
    uint32_t handsLoads = 0;          // GameWorld::loads() de la partida de la que son las armas guardadas
    bool leftGrip = false, leftGripWas = false;
    int dragHand = 1;                 // la mano que arrastra a un muerto
    struct RawHand { bool valid = false; float pos[3] = {0, 0, 0}, rot[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1}; } rawHand[2];  // los mandos, sin pegar al arma
    float lookStage[3] = {0, 0, -1};  // hacia dónde mira la cabeza, en STAGE
    float elbowAt[2][3] = {}, wristAt[2][3] = {};  // los antebrazos que se pintan
    f3::NifXform handBone[2];                      // y las manos
    float headLevel[3] = {0, 0, 0};   // la cabeza sin su inclinación
    // La mira del arma que lleva
    f3x::ScopeView scope;
    f3::ScopeFit scopeAt;
    uint32_t scopeWeapon = 0;
    float scopeZoom = 1;
    bool scopeOn = false;
    float handBusy = 0;  // lo que queda sin pelear después de soltar algo: el gesto de lanzarlo no es un puñetazo
    float rightHandRot[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    XrTime lastTime = 0;
    float animTime = 0;   // reloj de las animaciones (s)
    float borderSaid = 0;  // hasta cuándo no se repite el aviso del borde del mapa
    // Efectos: los de la celda interior, los que se ven en este fotograma (también los de fuera) y su programa
    f3::SceneFx fx;
    f3::FxFrame fxFrame;
    f3::NewYear snow;
    GLuint snowTexture = 0;
    float festiveAsk = -9;  // cuándo se pidieron los adornos (animTime)
    fxgl::Particles particles;
    SoftGl soft;     // sombras del suelo y resplandores del modo Quality (soft_gl.h)
    BurstGl bursts;  // fogonazos, impactos, sangre y explosiones (burst_gl.h)
    fxgl::MagicUniforms magicUniforms;
    fxgl::Uniforms fxUniforms;
    f3::RegionLight regionLight;
    double fxTime = 0;
    f3::DoorAnimator doorAnim;  // puertas de la celda interior que se están abriendo o cerrando (o abiertas)
    // Paleta de huesos de cada personaje en este fotograma: [colocación][forma] -> 12 floats por hueso
    std::vector<std::vector<std::vector<float>>> palettes;

    // Cuerpo del jugador (src/world/player_body): lo monta el hilo de carga la primera vez
    std::shared_ptr<f3::PlayerBody> body;
    std::vector<f3::Image> bodyImages;      // texturas decodificadas, hasta que se suben
    std::atomic<bool> bodyLoaded{false};
    bool bodyUp = false;
    std::vector<GpuShape> bodyShapes;
    std::vector<GpuShape> weaponShapes;  // arma de la mano derecha (rígida, con el nodo Weapon)
    bool weaponShown = false;
    f3::NifXform weaponWorld;
    std::vector<GLuint> bodyTextures;
    f3::BodyPoseState bodyState;
    std::vector<std::vector<float>> bodyPalette;  // por forma
    // El cuerpo se vuelve a montar al cambiar la ropa, el sexo, la raza o la edad del jugador (rebuildBody)
    bool bodyStale = false;
    uint32_t facesSeen = 0;      // FaceState::revision() ya aplicada a la celda y al cuerpo
    float bodyHeight = 1;        // altura de la raza: de niño, los ojos quedan más bajos
    XrAction handPoseAction = XR_NULL_HANDLE, grabAction = XR_NULL_HANDLE;  // agarrar: grip derecho
    // Dedos (por mano): gatillo (valor y toque), grip (valor) y pulgar tocando botones o stick
    XrAction fingerIndexAction = XR_NULL_HANDLE, fingerIndexTouchAction = XR_NULL_HANDLE,
             fingerGripAction = XR_NULL_HANDLE, fingerThumbAction = XR_NULL_HANDLE;
    XrPath handPath[2] = {XR_NULL_PATH, XR_NULL_PATH};
    XrSpace gripSpace[2] = {XR_NULL_HANDLE, XR_NULL_HANDLE};
    f3::HandAim handAim;  // hacia dónde apunta el mando derecho, visto desde su agarre
    bool rightHandValid = false;
    float rightHandPos[3] = {0, 0, 0};  // mundo del juego

    // Exteriores (android/exterior_gl.*): mientras está activo, no hay celda interior cargada
    f3x::ExteriorView exterior;
    bool exteriorInit = false;
    // Cambio de celda pedido por la partida (guion, puerta, partida cargada): se hace entre sistemas, cuando nadie
    // está recorriendo la escena
    struct {
        bool wanted = false;
        uint32_t world = 0;   // != 0: exterior
        std::string cell;
        float pos[3] = {0, 0, 0}, yaw = 0;
        bool save = false;    // se carga una partida: las fichas también en los interiores
    } move;
    std::vector<uint8_t> startSave;  // partida guardada con la que se empieza (botón Continuar)
    bool exteriorSnap = false;  // poner al jugador sobre el suelo en cuanto llegue su celda
    f3x::ExteriorView::DoorRef aimedExtDoor;
    ExtraRefs extras;  // lo que la partida pone en escena y la celda no trae montado
    unsigned frame = 0;
    // Cooperativo, sala de prueba (Tests > Co-op test): el otro jugador de la wifi, sin partida. Manda el anfitrión; el
    // invitado empieza sin celda y va a la suya
    RemotePlayer coop;
    bool coopWanted = false, coopMine = false;  // coopMine: coopPose es de este fotograma
    f3net::Role coopRole = f3net::Role::kHost;
    std::string coopAddress, coopCell;  // coopCell y coopCellId: la última celda buscada (coopPlace)
    uint32_t coopCellId = 0;
    f3net::Pose coopPose;
    vrtext::Panel badge;                          // PORT DEV, sobre su cabeza
    // Los otros jugadores, hasta dos: en la sala o, de visita, en la partida
    static constexpr int kFriends = f3::HelpSignal::kFriends;
    FriendBody friendBody[kFriends];
    std::vector<std::vector<float>> coopPalette[kFriends];  // como bodyPalette
    // Su aspecto (net/look.h): se monta en un hilo y se sube poco a poco. Sin body, se le pinta con el cuerpo propio
    // Los muertos a los que les quitan ropa (updateUndressed): el que se está montando sin ella, y los que esperan
    struct Undress {
        uint32_t ref = 0;
        unsigned loads = 0;  // GameWorld::loads: de otra partida ya no vale
        f3::ActorModel made;
        bool ok = false;
        std::atomic<bool> done{false};
    };
    std::shared_ptr<Undress> undress;
    std::set<uint32_t> undressNext;
    struct FriendModel {
        struct Job {
            std::shared_ptr<f3::PlayerBody> body;
            std::vector<f3::Image> images;
            uint32_t number = 0;
            bool ok = false;
            std::atomic<bool> done{false};
        };
        std::shared_ptr<Job> job;
        std::vector<GLuint> fresh;       // las texturas de job ya subidas
        uint32_t asked = 0;              // HelpSignal::lookNumber que se ha montado, o se está montando
        std::shared_ptr<f3::PlayerBody> body;
        std::vector<GpuShape> shapes, weaponShapes;
        std::vector<GLuint> textures;
    } friendModel[kFriends];
    std::vector<uint8_t> hero;                    // el personaje del online, tal como está guardado
    std::future<void> heroWrite;
    bool exporting = false;                       // copiando las partidas a Download (VrActivity.exportSaves)
    std::future<f3::PcExports> pcExport;          // las que vinieron de un PC, otra vez en .fos; luego se copian todas
    f3::PcExports pcExported;
    std::future<f3::PcImport> pcImport;           // las partidas de PC elegidas en la pantalla 2D
    bool pcAsked = false;
    f3::HelpSignal help;                          // balizas de ayuda, en la partida
    std::atomic<bool> noTextures{false};          // pidió las suyas (Own Textures) y en Data no hay: decírselo
    bool helpBusy = false;                        // oyendo los avisos de la red
    bool visitWifi = false;                       // sin ahorro de energía, desde que hay alguien con quien estar
};

bool xrOk(XrResult r, const char* what) {
    if (XR_FAILED(r)) {
        LOGE("%s falló: %d", what, int(r));
        return false;
    }
    return true;
}

// ---------------------------------------------------------------- Java
int javaOpen(App& app, const char* name) {
    jobject act = app.android->activity->clazz;
    jclass cls = app.env->GetObjectClass(act);
    jmethodID mid = app.env->GetMethodID(cls, "openDataFile", "(Ljava/lang/String;)I");
    jstring s = app.env->NewStringUTF(name);
    int fd = app.env->CallIntMethod(act, mid, s);
    app.env->DeleteLocalRef(s);
    app.env->DeleteLocalRef(cls);
    return fd;
}

double steadySeconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// El entorno de Java de este hilo, sea el que sea; al acabar el hilo, se suelta solo
JNIEnv* threadEnv(JavaVM* vm) {
    struct Here {
        JavaVM* vm = nullptr;
        ~Here() { if (vm) vm->DetachCurrentThread(); }
    };
    thread_local Here here;
    JNIEnv* env = nullptr;
    if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_OK) return env;
    if (vm->AttachCurrentThread(&env, nullptr) != JNI_OK) return nullptr;
    here.vm = vm;
    return env;
}

// Las texturas que haya en la carpeta Data/Textures del jugador, si las ha pedido (data/own_textures.h)
void listOwnTextures(App& app, f3::GameData& gd) {
    JNIEnv* env = threadEnv(app.android->activity->vm);
    if (!env) return;
    const double from = steadySeconds();
    jobject act = app.android->activity->clazz;
    jclass cls = env->GetObjectClass(act);
    std::vector<std::string> names;
    if (auto all = static_cast<jobjectArray>(env->CallObjectMethod(act, env->GetMethodID(cls, "listTextures", "()[Ljava/lang/String;")))) {
        const jsize n = env->GetArrayLength(all);
        names.reserve(size_t(n));
        for (jsize i = 0; i < n; ++i) {
            auto js = static_cast<jstring>(env->GetObjectArrayElement(all, i));
            const char* c = env->GetStringUTFChars(js, nullptr);
            names.emplace_back(c);
            env->ReleaseStringUTFChars(js, c);
            env->DeleteLocalRef(js);
        }
        env->DeleteLocalRef(all);
    }
    const jmethodID open = env->GetMethodID(cls, "openTexture", "(I)I");
    env->DeleteLocalRef(cls);
    gd.own.set(names, [vm = app.android->activity->vm, act, open](int i) -> std::FILE* {
        JNIEnv* e = threadEnv(vm);
        const int fd = e ? e->CallIntMethod(act, open, jint(i)) : -1;
        return fd >= 0 ? fdopen(fd, "rb") : nullptr;
    });
    app.noTextures = !gd.own.count();
    LOGI("texturas propias: %zu de %zu archivos, en %.2f s", gd.own.count(), names.size(), steadySeconds() - from);
}


std::string javaString(App& app, const char* method) {
    jobject act = app.android->activity->clazz;
    jclass cls = app.env->GetObjectClass(act);
    jmethodID mid = app.env->GetMethodID(cls, method, "()Ljava/lang/String;");
    auto js = static_cast<jstring>(app.env->CallObjectMethod(act, mid));
    const char* c = app.env->GetStringUTFChars(js, nullptr);
    std::string out = c;
    app.env->ReleaseStringUTFChars(js, c);
    app.env->DeleteLocalRef(js);
    app.env->DeleteLocalRef(cls);
    return out;
}

bool javaBool(App& app, const char* method) {
    jobject act = app.android->activity->clazz;
    jclass cls = app.env->GetObjectClass(act);
    jmethodID mid = app.env->GetMethodID(cls, method, "()Z");
    bool v = app.env->CallBooleanMethod(act, mid);
    app.env->DeleteLocalRef(cls);
    return v;
}

// Report a Problem: el navegador, con el issue ya relleno, y el registro entero en el portapapeles
void openReport(App& app) {
    f3::SessionLog::get().flush();
    f3::ReportInfo info;
    info.version = "" F3_VERSION " (" F3_COMMIT ")";
    info.headset = javaString(app, "headset");
    if (f3::GameWorld* w = app.game.active() ? app.game.world() : nullptr) {
        info.place = w->placeName(w->playerCellId());
        char at[160];
        float p[3];
        const uint32_t space = w->playerSpace(p);
        std::snprintf(at, sizeof(at), "Position: %08X (%.0f, %.0f, %.0f)", space, double(p[0]), double(p[1]), double(p[2]));
        info.state = at;
    }
    const std::string raw = f3::SessionLog::get().tail(200 * 1024);
    std::string whole = f3::reportLog(raw, false);
    constexpr size_t kMost = 50 * 1024;  // GitHub admite 65536 letras por issue
    if (whole.size() > kMost) whole = whole.substr(whole.find('\n', whole.size() - kMost) + 1);
    const std::string url = f3::reportUrl(info, f3::reportLog(raw, true));
    LOGI("informe: %zu letras de registro copiadas", whole.size());
    jobject act = app.android->activity->clazz;
    jclass cls = app.env->GetObjectClass(act);
    jmethodID mid = app.env->GetMethodID(cls, "openReport", "(Ljava/lang/String;[B)Z");
    jstring link = app.env->NewStringUTF(url.c_str());
    jbyteArray text = app.env->NewByteArray(jsize(whole.size()));  // NewStringUTF no admite cualquier UTF-8
    app.env->SetByteArrayRegion(text, 0, jsize(whole.size()), reinterpret_cast<const jbyte*>(whole.data()));
    app.env->CallBooleanMethod(act, mid, link, text);
    app.env->DeleteLocalRef(text);
    app.env->DeleteLocalRef(link);
    app.env->DeleteLocalRef(cls);
}

std::vector<std::string> javaList(App& app, const std::string& dir) {
    std::vector<std::string> out;
    jobject act = app.android->activity->clazz;
    jclass cls = app.env->GetObjectClass(act);
    jmethodID mid = app.env->GetMethodID(cls, "listDataDir", "(Ljava/lang/String;)[Ljava/lang/String;");
    jstring s = app.env->NewStringUTF(dir.c_str());
    auto arr = static_cast<jobjectArray>(app.env->CallObjectMethod(act, mid, s));
    if (arr) {
        jsize n = app.env->GetArrayLength(arr);
        for (jsize i = 0; i < n; ++i) {
            auto js = static_cast<jstring>(app.env->GetObjectArrayElement(arr, i));
            const char* c = app.env->GetStringUTFChars(js, nullptr);
            out.emplace_back(c);
            app.env->ReleaseStringUTFChars(js, c);
            app.env->DeleteLocalRef(js);
        }
        app.env->DeleteLocalRef(arr);
    }
    app.env->DeleteLocalRef(s);
    app.env->DeleteLocalRef(cls);
    return out;
}

// ---------------------------------------------------------------- sonido (android/audio_android.cpp)
// Ruta de Data con '\' (como la guarda el juego) -> ruta para el selector de Android, con '/'
std::string slashPath(std::string p) {
    std::replace(p.begin(), p.end(), '\\', '/');
    return p;
}

void startAudio(App& app) {
    // Sonido y voces del juego base y de cada DLC que esté en la carpeta (sus voces van en "<DLC> - Main.bsa")
    std::vector<int> fds;
    for (const std::string& pl : f3::gamePlugins())
        for (const std::string& n : f3::pluginSoundArchives(pl)) {
            int fd = javaOpen(app, n.c_str());
            if (fd >= 0 || pl == f3::gamePlugins()[0]) fds.push_back(fd);
        }
    f3a::LooseFiles loose;
    loose.open = [&app](const std::string& path) -> FILE* {
        int fd = javaOpen(app, slashPath(path).c_str());
        return fd >= 0 ? fdopen(fd, "rb") : nullptr;
    };
    loose.list = [&app](const std::string& dir) { return javaList(app, slashPath(dir)); };
    if (!f3a::start(fds, std::move(loose))) LOGE("sin sonido");
}

// ---------------------------------------------------------------- carga (hilo aparte)
// Hilo de carga: abre los datos (la primera vez) y monta la celda.
// Ficheros del juego abiertos por Java: cada plugin (Fallout3.esm y los DLC que estén) con sus BSA de mallas y texturas
struct PluginFds {
    std::string name;
    int esm = -1;
    std::vector<int> bsa;
};

constexpr const char* kNoCell = "-";  // solo los datos y el cuerpo, sin entrar en ninguna celda
void loadCellAsync(App& app, std::string cell, std::vector<PluginFds> plugins, const float* spawnPos, float spawnYaw) {
    app.loadDone = false;
    auto out = std::make_unique<Loaded>();
    if (spawnPos) {
        out->hasSpawnOverride = true;
        std::memcpy(out->spawnPos, spawnPos, sizeof(out->spawnPos));
        out->spawnYaw = spawnYaw;
    }
    std::shared_ptr<f3::EsmFile> esm = app.esm;
    std::shared_ptr<f3::GameData> gd = app.gameData;
    ++app.loaders;
    std::thread([&app, out = std::move(out), cell, plugins, esm, gd]() mutable {
        struct Leaving {
            std::atomic<int>& n;
            ~Leaving() { --n; }  // lo último: después, la App puede dejar de existir
        } leaving{app.loaders};
        std::string err;
        if (!esm) {
            // Se lee directamente del descriptor que da el selector de Android: reabrirlo por ruta
            // (/proc/self/fd/N) pasaría otra vez por los permisos del almacenamiento y fallaría.
            auto adopt = [](int fd) -> FILE* { return fd >= 0 ? fdopen(fd, "rb") : nullptr; };
            esm = std::make_shared<f3::EsmFile>();
            gd = std::make_shared<f3::GameData>();
            // Las figuras de origami vienen en el APK
            if (AAsset* a = AAssetManager_open(app.android->activity->assetManager, "origami.pak", AASSET_MODE_BUFFER)) {
                std::vector<uint8_t> pak(size_t(AAsset_getLength64(a)));
                const bool ok = AAsset_read(a, pak.data(), pak.size()) == int(pak.size()) && f3::loadOrigami(pak);
                AAsset_close(a);
                LOGI("figuras de origami: %zu%s", f3::origamiCount(), ok ? "" : " (no se leen)");
            }
            // Y el cartel y la corona de Año Nuevo
            if (AAsset* a = AAssetManager_open(app.android->activity->assetManager, "new_year.pak", AASSET_MODE_BUFFER)) {
                std::vector<uint8_t> all(size_t(AAsset_getLength64(a)));
                if (AAsset_read(a, all.data(), all.size()) != int(all.size()) || !f3::loadFestive(all)) LOGE("new_year.pak no se lee");
                AAsset_close(a);
            }
            if (AAsset* a = AAssetManager_open(app.android->activity->assetManager, "whale_numbers.r8", AASSET_MODE_BUFFER)) {
                std::vector<uint8_t> all(size_t(AAsset_getLength64(a)));
                if (AAsset_read(a, all.data(), all.size()) != int(all.size()) || !f3::loadWhaleNumbers(std::move(all))) LOGE("ballena: las cifras no se leen");
                AAsset_close(a);
            }
            auto closeAll = [&](size_t from) {
                for (size_t i = from; i < plugins.size(); ++i) {
                    if (plugins[i].esm >= 0) close(plugins[i].esm);
                    for (int fd : plugins[i].bsa)
                        if (fd >= 0) close(fd);
                }
            };
            for (size_t i = 0; i < plugins.size() && out->error.empty(); ++i) {
                const PluginFds& pl = plugins[i];
                FILE* f = adopt(pl.esm);
                bool ok = f && (i == 0 ? esm->load(f, pl.name, &err) : esm->addPlugin(f, pl.name, &err));  // lo cierran
                if (!ok) {
                    for (int fd : pl.bsa)
                        if (fd >= 0) close(fd);
                    if (i == 0) {
                        out->error = "no se pudo leer " + pl.name + " " + err;
                        closeAll(i + 1);
                        break;
                    }
                    LOGE("%s no se carga (se juega sin él): %s", pl.name.c_str(), err.c_str());
                    continue;
                }
                const auto& st = esm->pluginStats(size_t(esm->pluginIndex(pl.name)));
                LOGI("plugin %s: %zu registros nuevos, %zu sustituidos, %zu formID renumerados", pl.name.c_str(), st.added,
                     st.overridden, st.remapped);
                for (int fd : pl.bsa) {
                    auto a = std::make_unique<f3::BsaArchive>();
                    FILE* bf = adopt(fd);
                    if (!bf || !a->open(bf, &err)) {
                        if (i == 0) { out->error = "no se pudo abrir un BSA: " + err; break; }
                        LOGE("%s: un BSA no se abre: %s", pl.name.c_str(), err.c_str());
                        continue;
                    }
                    gd->addArchive(std::move(a));  // el BSA se queda el fichero abierto
                }
                if (!out->error.empty()) closeAll(i + 1);
            }
            if (app.options.ownTextures && out->error.empty()) listOwnTextures(app, *gd);
            if (out->error.empty()) {
                esm->byEditorId("");  // el índice de nombres, aquí: si no, lo hacía el menú al primer clic, y se paraba
                app.esm = esm;
                app.gameData = gd;
            }
        }
        if (out->error.empty() && !app.bodyLoaded) {
            auto body = std::make_shared<f3::PlayerBody>();
            std::string why;
            if (f3::buildPlayerBody(*esm, *gd, *body, &why)) {
                // Arma en la mano derecha: de momento la pistola de 10 mm (aún no hay inventario)
                std::string whyW;
                std::string whyL;
                if (f3::loadPlayerLocomotion(*gd, *body, &whyL))
                    LOGI("andar: animaciones cargadas (%.0f u/s de pie, %.0f agachado; agachado baja %.0f)",
                         body->locoSpeed[0], body->locoSpeed[1], body->crouchDrop);
                else
                    LOGE("andar: faltan %s", whyL.c_str());
                if (f3::loadPlayerWeapon(*esm, *gd, "Weap10mmPistol", *body, &whyW))
                    LOGI("arma: %s, %zu formas", body->weaponName.c_str(), body->weapon.shapes.size());
                else
                    LOGE("arma: %s", whyW.c_str());
                std::vector<uint8_t> buf;
                app.bodyImages.resize(body->textures.size());
                for (size_t i = 0; i < body->textures.size(); ++i)
                    if (gd->read(body->textures[i], buf)) f3::decodeSceneTexture(body->textures[i], buf, app.bodyImages[i], 1024);
                app.body = body;
                LOGI("cuerpo del jugador: %zu formas, %zu texturas", body->model.shapes.size(), body->textures.size());
            } else {
                LOGE("cuerpo del jugador: %s", why.c_str());
            }
            app.bodyLoaded = true;
        }
        if (out->error.empty() && cell == kNoCell) {
            app.loadDone = true;
            return;
        }
        // Exterior: "@Mundo x y", o el EditorID de un WRLD como primera palabra ("Wasteland -4 -4")
        bool exterior = !cell.empty() && cell[0] == '@';
        if (out->error.empty() && !exterior && !cell.empty()) {
            const f3::Record* w = esm->byEditorId(cell.substr(0, cell.find(' ')));
            exterior = w && w->type == f3::fourcc("WRLD");
        }
        if (out->error.empty() && exterior) {
            out->exteriorStart = cell[0] == '@' ? cell.substr(1) : cell;  // lo monta el hilo principal (exterior_gl)
            app.loaded = std::move(out);
            app.loadDone = true;
            return;
        }
        if (out->error.empty() && !f3::buildCell(*esm, *gd, cell, out->scene, &err)) out->error = err;
        if (out->error.empty()) {
            std::vector<uint8_t> buf;
            out->images.resize(out->scene.textures.size());
            size_t room = 0;  // lo que van a ocupar en la gráfica
            for (size_t i = 0; i < out->scene.textures.size(); ++i)
                if (gd->read(out->scene.textures[i], buf, f3::OwnTextures::side(room)) && f3::decodeSceneTexture(out->scene.textures[i], buf, out->images[i], 1024))
                    room += out->images[i].blocks.empty() ? out->images[i].rgba.size() * 4 / 3 : out->images[i].blocks.size();
            LOGI("texturas de la celda: %zu MB%s", room >> 20, gd->own.count() ? ", con las propias" : "");
            out->collision.build(out->scene);
            out->occlusion.build(out->scene);
            const auto waterStart = std::chrono::steady_clock::now();
            f3::buildIndoorWater(*esm, out->scene, out->collision, out->water);
            if (!out->water.empty())
                LOGI("agua de la celda: %zu superficies, %.1f ms", out->water.size(), std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - waterStart).count());
            f3::placeActorsOnGround(out->scene, out->collision);
            if (fxgl::relief) {
                f3::sceneSpots(out->scene, out->collision);
                f3::sceneHalos(*gd, out->scene);
                LOGI("focos de las lámparas: %zu; resplandores: %zu", out->scene.spots.size(), out->scene.halos.size());
            }
            LOGI("celda %s: %zu colocadas, %zu modelos, %zu texturas, %zu triángulos de colisión, %zu puertas",
                 cell.c_str(), out->scene.placements.size(), out->scene.models.size(), out->scene.textures.size(),
                 out->collision.triangleCount(), out->scene.doors.size());
        } else {
            LOGE("%s", out->error.c_str());
        }
        app.loaded = std::move(out);
        app.loadDone = true;
    }).detach();
}

std::string saveDir(const App& app) {
    const char* p = app.android->activity->internalDataPath;
    return std::string(p ? p : "") + "/partidas";
}

std::vector<std::pair<std::string, std::string>> saveListAtStart(App& app) {
    // Exposición automática: se quita con un fichero "sin_exposicion" en Android/data/io.f3quest/files
    if (const char* ext = app.android->activity->externalDataPath) {
        FILE* f = std::fopen((std::string(ext) + "/sin_exposicion").c_str(), "rb");
        app.exposureOff = f != nullptr;
        if (f) std::fclose(f);
        LOGI("exposición automática: %s", app.exposureOff ? "quitada" : "puesta");
        // La brújula, igual, con "sin_brujula"
        f = std::fopen((std::string(ext) + "/sin_brujula").c_str(), "rb");
        app.compass.off = f != nullptr;
        if (f) std::fclose(f);
    }
    app.game.setSaveDir(saveDir(app));
    return app.game.saveList();
}

std::string optionsPath(const App& app) {
    const char* p = app.android->activity->internalDataPath;
    return std::string(p ? p : "") + "/ajustes.txt";
}

void toggleSeated(App& app) {
    app.seated = app.options.seated = javaBool(app, "toggleSeated");
    app.eyes.recenter();
    LOGI("postura: %s", app.seated ? "sentado" : "de pie");
}

// Lo del menú Ajustes, a cada parte. Se llama en cada fotograma: el mundo y el combate se crean más tarde
void applyOptions(App& app, bool changed) {
    const f3::GameOptions& o = app.options;
    app.snapTurn = o.snapTurn;
    app.compass.color = f3::GameOptions::color(o.hudColor);
    app.compass.opacity = o.hudOpacity;
    app.compass.onHand = o.handHealth;
    app.game.setHud(f3::GameOptions::color(o.hudColor), o.hudOpacity, o.dialogueSubs, o.generalSubs, o.subtitleY());
    const f3::MenuLook look = o.menuLook();
    app.game.setMenus(look);
    app.raceMenu.setMenus(look.sizeFor(0.56f), look.distance);
    app.loading.setMenus(look);
    app.coop.setMenus(look);
    pipboySetMenus(app.pip, look);
    pipboySetColor(app.pip, f3::GameOptions::color(o.pipColor), o.pipColor == 0);
    if (app.pip.large != o.pipFront) app.pip.large = o.pipFront, app.pip.floatingSet = false;
    if (f3::GameWorld* w = app.game.world())
        w->saveOnRest = o.saveOnRest, w->saveOnWait = o.saveOnWait, w->saveOnTravel = o.saveOnTravel, w->moreGestures = o.moreGestures;
    if (f3::CombatWorld* c = app.systemsUp ? app.combat.combat() : nullptr)
        c->byPlayer = o.damageByPlayer(), c->toPlayer = o.damageToPlayer(), c->vatsClassic = o.vatsMode == 1,
        c->bulletCamera = o.bulletCamera, c->preciseMoves = o.solidNpcs;
    app.combat.setVatsLook(f3::GameOptions::color(o.hudColor), o.vatsScale(), o.vatsMetres());
    app.combat.setAmmoAlpha(o.hudOpacity);
    if (app.running && app.rate.set(o.refreshRate()))
        LOGI("pantalla: %.0f Hz pedidos (%d), nivel %s de la GPU pedido (%d)", double(o.refreshRate()), int(app.rate.result), app.rate.high ? "alto" : "moderado",
             int(app.rate.gpu));
    if (!changed) return;
    f3a::volumes(o);
    // Giro y postura los guarda Android, con lo de la pantalla 2D
    if (javaBool(app, "getSnapTurn") != o.snapTurn) javaBool(app, "toggleSnapTurn");
    if (javaBool(app, "getSeated") != o.seated) toggleSeated(app);
    if (!o.save(optionsPath(app))) LOGE("ajustes: no se pueden guardar en %s", optionsPath(app).c_str());
}

void listSavesInTitle(App& app, bool first) {
    auto saves = first ? saveListAtStart(app) : app.game.saveList();
    std::vector<f3::StartMenuView::State::Save> details;
    for (const auto& e : app.game.saveEntries()) details.push_back(f3::titleSave(e.name, e.header, e.player));
    first ? app.title.open(std::move(saves), std::move(details)) : app.title.setList(std::move(saves), std::move(details));
}

// Export: las partidas, copiadas por la parte Java en Download/F3Quest, donde se ven con el cable
void updateExport(App& app) {
    if (app.pcExport.valid() && app.pcExport.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        app.pcExported = app.pcExport.get();
        LOGI("partidas para el PC: %d en .fos, %d no se han podido, %d sin su original; %s", app.pcExported.done, app.pcExported.failed, app.pcExported.noBase, app.pcExported.log.c_str());
        app.exporting = javaBool(app, "exportSaves");
    }
    if (!app.exporting) return;
    const std::string r = javaString(app, "exported");  // copiadas, que ya estaban, que han fallado
    int done = 0, had = 0, bad = 0;
    if (std::sscanf(r.c_str(), "%d %d %d", &done, &had, &bad) != 3) return;
    app.exporting = false;
    LOGI("partidas a Download: %d copiadas, %d ya estaban, %d han fallado", done, had, bad);
    const f3::PcExports& pc = app.pcExported;
    std::string more = bad ? std::to_string(bad) + " could not be copied." : "Connect the headset to a PC to take them. Import brings them back.";
    if (pc.failed || pc.noBase) more = std::to_string(pc.failed + pc.noBase) + " could not be turned back into a PC save.";
    else if (pc.done && !bad) more = "The .fos ones are for Fallout 3 on PC. Keep your original PC save.";
    if (done || had) app.title.tell(done == 1 ? "1 save copied to Download/F3Quest." : done ? std::to_string(done) + " saves copied to Download/F3Quest." : "Your saves are already in Download/F3Quest.", more);
    else app.title.tell("Nothing was exported.", "The saves could not be copied to Download.");
}

// Las partidas de PC que ha dejado elegidas la pantalla 2D: a la lista, en otro hilo, en cuanto está el ESM
void updateImport(App& app) {
    if (!app.pcAsked) {
        app.pcAsked = true;
        const char* p = app.android->activity->internalDataPath;
        const std::string in = std::string(p ? p : "") + "/importar";
        if (f3::pcSavesWaiting(in))
            app.pcImport = std::async(std::launch::async, [esm = app.esm.get(), in, store = f3::SaveStore(saveDir(app))] { return f3::importPcSaves(*esm, in, store); });
    }
    if (!app.pcImport.valid() || app.pcImport.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    const f3::PcImport r = app.pcImport.get();
    LOGI("partidas de PC: %d a la lista, %d no se pueden traer %s", r.done, r.failed, r.errors.c_str());
    if (r.done) app.game.savesChanged(), listSavesInTitle(app, false);
    const std::string bad = r.failed == 1 ? "1 file is not a Fallout 3 save that can be used here." : std::to_string(r.failed) + " files are not Fallout 3 saves that can be used here.";
    if (r.done) app.title.tell(r.done == 1 ? "1 save imported." : std::to_string(r.done) + " saves imported.", r.failed ? bad : "You will find it under Continue and Load.");
    else app.title.tell("Nothing was imported.", bad);
}

// Pantalla de carga de una partida que empieza: la nueva o la de startSave
void openFirstLoading(App& app) {
    f3::SaveHeader to;
    const bool saved = !app.startSave.empty() && f3::readSaveHeader(app.startSave, to);
    app.loading.open(saved ? LoadScreenVr::Kind::kFull : LoadScreenVr::Kind::kNewGame, to.world ? to.world : to.cell,
                     saved && f3::savedPlaceScreensOnly(app.startSave));
}

// Pantalla de título (como la del juego). Lo elegido:
// Nueva -> la partida nueva de siempre (vídeo de introducción y CG00 en el Refugio que ya se está leyendo);
// Continuar / Cargar -> esa partida (la partida se coloca sola en su celda: GameVr::onMovePlayer);
// Ajustes -> la pantalla 2D (carpeta Data, giro, postura); Salir -> se cierra la app.
void updateTitle(App& app, const XrPosef& view, const XrVector3f& headPos) {
    if (!app.title.hasData() && app.esm && app.gameData) {
        app.title.setData(*app.esm, app.gameData);
        if (!app.title.inGame()) {
            int fd = javaOpen(app, "Credits.txt");
        if (FILE* f = fd >= 0 ? fdopen(fd, "rb") : nullptr) {
            std::string text;
            char buf[4096];
            size_t n;
            while ((n = fread(buf, 1, sizeof buf, f)) > 0) text.append(buf, n);
            fclose(f);
            app.title.setCredits(f3::gameTextToUtf8(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
        }
        f3a::titleMusic(true);
        }
    }
    if (!app.title.inGame() && app.esm) updateImport(app);
    if (!app.title.inGame()) updateExport(app);
    if (!app.title.inGame() && !app.updateTold && steadySeconds() >= app.updateAsk) {
        app.updateAsk = steadySeconds() + 0.5;
        if (const std::string v = javaString(app, "newVersion"); !v.empty()) app.title.offerUpdate(v), app.updateTold = true;
    }
    XrPosef head = view;
    head.position = headPos;
    app.title.update(head, app.gameInput.stickX, app.gameInput.stickY, app.gameInput.select, app.titleBack, app.titleMore);
    if (app.title.takeOptionsChanged()) applyOptions(app, true);
    std::string save;
    const TitleMenuVr::Choice choice = app.title.take(&save);
    if (choice != TitleMenuVr::Choice::kNone && (app.pcExport.valid() || app.exporting)) {
        app.title.tell("Your saves are still being copied.", "One moment.");
        return;
    }
    switch (choice) {
    case TitleMenuVr::Choice::kNone: return;
    case TitleMenuVr::Choice::kNew:
    case TitleMenuVr::Choice::kNewOutside:
        app.newOutside = choice == TitleMenuVr::Choice::kNewOutside;
        LOGI("título: nueva partida%s", app.newOutside ? ", ya fuera del Refugio" : "");
        app.newGame = true;
        break;
    case TitleMenuVr::Choice::kContinue:
    case TitleMenuVr::Choice::kLoad: {
        f3::SaveStore store(saveDir(app));
        std::string err;
        if (!store.read(save, app.startSave, &err)) {
            LOGE("título: no se lee la partida %s: %s", save.c_str(), err.c_str());
            return;
        }
        f3::keepPcBaseOf(saveDir(app), app.startSave);
        LOGI("título: se carga %s", save.c_str());
        app.newGame = true;  // con startSave, GameVr carga la partida en vez de empezar CG00
        break;
    }
    case TitleMenuVr::Choice::kImport: javaBool(app, "openImport"); return;
    case TitleMenuVr::Choice::kExport:
        if (!app.esm) return app.title.tell("The game files are still being read.", "Try again in a moment.");
        app.title.tell("Copying your saves to Download/F3Quest.", "One moment.");
        app.pcExport = std::async(std::launch::async, [esm = app.esm.get(), store = f3::SaveStore(saveDir(app))] { return f3::exportPcSaves(*esm, store); });
        return;
    case TitleMenuVr::Choice::kSettings: javaBool(app, "openSettings"); return;
    case TitleMenuVr::Choice::kUpdate: javaBool(app, "openUpdate"); return;
    case TitleMenuVr::Choice::kReport: openReport(app); return;
    case TitleMenuVr::Choice::kClosed:  // de Ajustes a la pausa, que sigue abierta
        app.title.close();
        pipboyIgnoreHeld(app.pip);
        return;
    case TitleMenuVr::Choice::kQuit: javaBool(app, "quitApp"); return;
    }
    // Sigue en el sitio del menú y con su música, como en el original, hasta que se pueda jugar
    openFirstLoading(app);
    app.loading.placeAt(app.title.anchor(), app.title.yaw());
    app.title.close();
}

void startLoading(App& app) {
    // Los descriptores se piden en el hilo principal (JNI); el resto va en otro hilo.
    // Fallout3.esm (obligatorio) y los DLC que haya en la carpeta, en el orden de carga del juego
    std::vector<PluginFds> plugins;
    for (const std::string& name : f3::gamePlugins()) {
        PluginFds p;
        p.name = name;
        p.esm = javaOpen(app, name.c_str());
        if (p.esm < 0 && !plugins.empty()) {
            LOGI("%s no está: se juega sin él", name.c_str());
            continue;
        }
        for (const std::string& b : f3::pluginArchives(name)) p.bsa.push_back(javaOpen(app, b.c_str()));
        plugins.push_back(std::move(p));
    }
    startAudio(app);
    std::string cell = javaString(app, "getStartCell");
    app.newGame = javaBool(app, "getNewGame");
    if (app.newGame) cell = "Vault101d";  // la partida nueva empieza en el Refugio 101 (CG00)
    if (javaBool(app, "getTitleScreen")) {
        // Pantalla de título: mientras se elige, se lee el ESM y el Refugio 101 por detrás (lo de Partida nueva)
        cell = "Vault101d";
        app.newGame = false;
        app.title.setSaves([store = f3::SaveStore(saveDir(app))](const std::string& n) { return store.picture(n); },
                           [&app](const std::string& n) { return app.game.removeSave(n); });
        listSavesInTitle(app, true);
    }
    f3::SaveHeader last;
    bool resume = false;
    if (javaBool(app, "getContinue")) {
        // Seguir la última guardada: su cabecera dice en qué celda se empieza a cargar
        f3::SaveStore store(saveDir(app));
        for (const auto& e : store.list()) {
            std::string err;
            if (!store.read(e.name, app.startSave, &err)) {
                LOGE("partida %s: %s", e.name.c_str(), err.c_str());
                continue;
            }
            f3::keepPcBaseOf(saveDir(app), app.startSave);
            last = e.header;
            resume = app.newGame = true;
            cell = last.cellEdid;
            if (last.world) {
                char w[40];
                std::snprintf(w, sizeof w, "@#%08X 0 0", last.world);
                cell = w;
            }
            LOGI("se sigue la partida %s: %s", e.name.c_str(), last.place.c_str());
            break;
        }
    }
    if (app.newGame) openFirstLoading(app);  // sin pasar por el título
    const std::string role = javaString(app, "getCoopRole");
    app.coopWanted = !app.newGame && !app.title.active() && !role.empty();
    if (app.coopWanted) {
        app.coopRole = role == "guest" ? f3net::Role::kGuest : f3net::Role::kHost;
        app.coopAddress = javaString(app, "getCoopAddress");
        if (app.coopRole == f3net::Role::kGuest) cell = kNoCell;  // la dirá el anfitrión
    }
    app.snapTurn = javaBool(app, "getSnapTurn");
    app.seated = javaBool(app, "getSeated");
    app.options.snapTurn = app.snapTurn;
    app.options.seated = app.seated;
    app.title.setOptions(&app.options);
    app.title.setSound([&app](const std::string& edid) { if (app.esm) f3a::menuSound(*app.esm, edid); });
    app.loading.setSound([&app](const std::string& edid) { if (app.esm) f3a::menuSound(*app.esm, edid); });
    f3a::volumes(app.options);
    loadCellAsync(app, cell, std::move(plugins), resume ? last.pos : nullptr, last.yaw);
}

// Libera de la GPU la celda interior actual
void releaseCell(App& app) {
    for (auto& shapes : app.models)
        for (GpuShape& g : shapes) {
            glDeleteVertexArrays(1, &g.vao);
            glDeleteBuffers(1, &g.vbo);
            glDeleteBuffers(1, &g.ibo);
        }
    app.models.clear();
    app.indoorWater.clear();
    for (GLuint t : app.textures)
        if (t) glDeleteTextures(1, &t);
    app.textures.clear();
    app.uploadedTextures = app.uploadedModels = 0;
    app.ready = false;
    app.aimedDoor = -1;
    app.palettes.clear();
    app.doorAnim.clear();
    app.fx.clear();
    app.loose.clear();
    app.extras.clear();
    if (app.combatScene) app.combat.setScene(nullptr, nullptr);  // antes de soltar la escena
    app.combat.setWorn({}, nullptr, app.headLevel, 0, 1);
    app.combatScene = false;
    app.soft.clear();
    app.loaded.reset();
    f3a::leaveCell();
}

// Como el original: a un interior, solo la rueda; a un exterior o cargando una partida, las fichas. place: celda o mundo
void openLoading(App& app, uint32_t place, bool interior) {
    const f3::GameWorld* w = app.game.world();
    app.loading.open(interior && !app.move.save ? LoadScreenVr::Kind::kInterior : LoadScreenVr::Kind::kFull, place, w && w->placeScreensOnly());
    app.move.save = false;
}

// Quita la pantalla de carga en cuanto se puede jugar, o si la carga ha fallado (se ve lo mismo que sin ella)
void updateLoading(App& app, const XrPosef& head) {
    if (!app.loading.hasData() && app.loadDone && app.esm && app.gameData) app.loading.setData(app.esm, app.gameData);
    if (app.loading.active()) {
        const bool failed = (app.loadDone && app.loaded && !app.loaded->error.empty()) || app.game.failed() ||
                            (app.loadDone && !app.loaded && !app.exterior.error().empty()) || app.loading.seconds() > LoadScreenVr::kLimitSeconds;
        const bool starting = app.newGame && !app.game.active();  // las misiones y la partida se leen con la celda ya puesta
        const bool here = app.exterior.active() ? app.exterior.ready(app.player) : app.ready && app.loaded;
        const bool playable = here && !starting && !app.move.wanted;
        const bool all = !app.exterior.active() || app.exterior.sceneryReady(app.player);
        if (!playable || failed) app.sceneryFrom = 0;
        else if (!all && !app.sceneryFrom) app.sceneryFrom = std::max(0.001, app.loading.seconds());
        const double waited = app.sceneryFrom ? app.loading.seconds() - app.sceneryFrom : 0;
        if (failed || (playable && (all || waited > LoadScreenVr::kScenerySeconds))) {
            LOGI("pantalla de carga: %.1f s%s, %.1f esperando al horizonte%s, fotograma más largo %.0f ms", app.loading.seconds(), failed ? " (sin acabar)" : "",
                 waited, all || failed ? "" : " (sin acabar)", app.loading.worstFrame() * 1000);
            app.sceneryFrom = 0;
            app.loading.close();
            f3a::titleMusic(false);
        } else if (app.loading.wantsPlayer() && !starting && app.character) {
            app.loading.setPlayer(app.character->menus().loadPlayer());
        }
    }
    if (!app.loading.active()) app.sceneryFrom = 0;
    app.exterior.hurry(app.loading.active());
    app.loading.update(head);
}

// Libera la celda actual de la GPU y carga otra (al cruzar una puerta)
void changeCell(App& app, const std::string& cell, const float spawnPos[3], float spawnYaw) {
    if (app.exterior.active()) app.exterior.stop();  // su hilo lee los BSA: se para antes de cargar
    app.move.wanted = false;
    const f3::Record* to = app.esm ? app.esm->byEditorId(cell) : nullptr;
    openLoading(app, to ? to->formId : 0, true);
    releaseCell(app);
    LOGI("cambiando a la celda %s", cell.c_str());
    loadCellAsync(app, cell, {}, spawnPos, spawnYaw);
}

// Pasa al exterior: suelta la celda interior y empieza a cargar las celdas de alrededor de pos.
// world: formID del WRLD (0: se busca por worldName).
void enterExterior(App& app, uint32_t world, const std::string& worldName, const float pos[3], float yaw, bool snap) {
    releaseCell(app);
    app.move.wanted = false;
    if (!app.exteriorInit) app.exteriorInit = app.exterior.init();
    app.exterior.setGlobals([&app](uint32_t id) {
        f3::GameWorld* w = app.game.world();
        return w ? float(w->quests().getGlobal(id)) : 0.0f;
    });
    if (world && app.game.world() && !app.exterior.worldspace(world))
        app.exterior.offerWorld(app.esm, app.game.world()->worldspace(world));
    app.exterior.start(app.esm, app.gameData, world, worldName);
    const f3::Record* to = world || !app.esm ? nullptr : app.esm->byEditorId(worldName);
    openLoading(app, to ? to->formId : world, false);
    std::memcpy(app.player, pos, sizeof(app.player));
    app.playerYaw = -yaw;  // el juego gira en sentido horario; aquí, antihorario
    app.velZ = 0;
    app.exteriorSnap = snap;
    app.aimedExtDoor = {};
    app.headToPlayer = true;  // la cabeza (no el centro de la zona de juego) en el punto de llegada de la puerta
    LOGI("entrando en el exterior %s (%.0f, %.0f, %.0f)", worldName.c_str(), pos[0], pos[1], pos[2]);
}

// Arranque directo en el exterior: celda de inicio "@Mundo x y" (por ejemplo "@Wasteland -3 -1")
void checkExteriorStart(App& app) {
    if (!app.loadDone || !app.loaded || app.loaded->exteriorStart.empty()) return;
    std::string spec = app.loaded->exteriorStart, name = spec;
    int x = 0, y = 0;
    size_t sp = spec.find(' ');
    if (sp != std::string::npos) {
        name = spec.substr(0, sp);
        std::sscanf(spec.c_str() + sp, "%d %d", &x, &y);
    }
    float pos[3] = {(float(x) + 0.5f) * f3::kExteriorCellSize, (float(y) + 0.5f) * f3::kExteriorCellSize, 0};
    float yaw = 0;
    bool exact = app.loaded->hasSpawnOverride;  // partida guardada: donde estaba
    if (exact) {
        std::memcpy(pos, app.loaded->spawnPos, sizeof(pos));
        yaw = app.loaded->spawnYaw;
    }
    uint32_t world = 0;
    if (!name.empty() && name[0] == '#') world = uint32_t(std::strtoul(name.c_str() + 1, nullptr, 16));
    enterExterior(app, world, name, pos, yaw, !exact);
}

GLuint makeTexture(const f3::Image& im) { return fxgl::uploadTexture(im); }

// Sube una forma. animated: su modelo tiene esqueleto animado (la piel se hace en la GPU si cabe en la paleta).
GpuShape makeGpuShape(const f3::NifShape& s, int si, bool animated, int texture, const std::vector<std::string>& textures) {
    size_t nv = s.positions.size() / 3;
    bool gpuSkin = s.skinned && animated && !s.skin.bones.empty() && s.skin.bones.size() <= 64 &&
                   s.rawPositions.size() == s.positions.size() && s.skin.vBone.size() == nv * 4 &&
                   s.skin.vWeight.size() == nv * 4;
    const std::vector<float>& pos = gpuSkin ? s.rawPositions : s.positions;
    const std::vector<float>& nrm = gpuSkin && s.rawNormals.size() == s.positions.size() ? s.rawNormals : s.normals;
    // posición, normal, uv (floats) + color rgba, huesos y pesos (bytes)
    constexpr size_t kStride = 44;
    std::vector<uint8_t> v(nv * kStride, 0);
    const float up[3] = {0, 0, 1};
    const uint8_t white[4] = {255, 255, 255, 255};
    for (size_t i = 0; i < nv; ++i) {
        uint8_t* o = &v[i * kStride];
        std::memcpy(o, &pos[i * 3], 12);
        std::memcpy(o + 12, nrm.empty() ? up : &nrm[i * 3], 12);
        if (!s.uvs.empty()) std::memcpy(o + 24, &s.uvs[i * 2], 8);
        std::memcpy(o + 32, s.colors.empty() ? white : &s.colors[i * 4], 4);
        if (gpuSkin)
            for (int q = 0; q < 4; ++q) {
                float wt = std::max(0.0f, s.skin.vWeight[i * 4 + q]);
                o[36 + q] = wt > 0 ? uint8_t(s.skin.vBone[i * 4 + q]) : 0;
                o[40 + q] = uint8_t(std::lround(std::min(wt, 1.0f) * 255.0f));
            }
    }
    GpuShape g;
    glGenVertexArrays(1, &g.vao);
    glBindVertexArray(g.vao);
    glGenBuffers(1, &g.vbo);
    glBindBuffer(GL_ARRAY_BUFFER, g.vbo);
    fxgl::verticesWithTangents(v, nv, gpuSkin ? s.rawTangents : s.tangents);
    glGenBuffers(1, &g.ibo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g.ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(s.indices.size() * 2), s.indices.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, kStride, (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, kStride, (void*)12);
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, kStride, (void*)24);
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, kStride, (void*)32);
    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 4, GL_UNSIGNED_BYTE, GL_FALSE, kStride, (void*)36);
    glEnableVertexAttribArray(5);
    glVertexAttribPointer(5, 4, GL_UNSIGNED_BYTE, GL_TRUE, kStride, (void*)40);
    glBindVertexArray(0);
    g.skinned = gpuSkin;
    g.shape = si;
    g.count = GLsizei(s.indices.size());
    g.texture = texture;
    g.glow = f3::glowTexture(textures, s);
    g.relief = s.unlit ? -1 : f3::reliefTexture(textures, s);
    g.gloss = s.gloss;
    if (g.relief >= 0) g.mirror = fxgl::Mirrors::get().want(s);
    g.hasColors = !s.colors.empty();
    g.blend = s.alphaBlend;
    g.cut = s.cutSolid();
    g.glass = s.glass();
    g.painted = s.paintedShadow();
    g.alone = s.alone;
    std::memcpy(g.center, s.center, sizeof(g.center));
    g.parts = s.parts;
    g.hair = s.hair;
    g.src = blendFactor(s.blendSrc);
    g.dst = blendFactor(s.blendDst);
    if (s.alphaTest) g.alphaRef = s.alphaRef / 255.0f;
    else if (s.alphaBlend) g.alphaRef = 0.004f;  // descarta lo totalmente transparente
    g.unlit = s.unlit;
    g.decal = s.decal();
    g.doubleSided = s.doubleSided || (s.alphaBlend && !s.hair && !g.cut && !s.pane);  // el pelo y lo macizo traen sus dos caras hechas: se pelearían
    g.fx = fxgl::ShapeFx(s);
    std::memcpy(g.emissive, s.emissive, sizeof(g.emissive));
    g.matAlpha = s.materialAlpha;
    return g;
}

// Sube a la GPU un poco cada fotograma para no congelar la imagen
void uploadSome(App& app) {
    if (!app.loadDone || app.ready || !app.loaded) return;
    Loaded& L = *app.loaded;
    if (!L.error.empty()) return;
    int budget = 24;
    while (app.uploadedTextures < L.images.size() && budget-- > 0) {
        app.textures.push_back(makeTexture(L.images[app.uploadedTextures++]));
    }
    budget = 48;
    while (app.uploadedModels < L.scene.models.size() && budget-- > 0) {
        size_t mi = app.uploadedModels++;
        const f3::NifModel& m = L.scene.models[mi];
        std::vector<GpuShape> shapes;
        for (size_t si = 0; si < m.shapes.size(); ++si)
            if (!f3::isWaterShape(m.shapes[si]) || !app.indoorWater.works())  // el agua, con su programa
                shapes.push_back(makeGpuShape(m.shapes[si], int(si), L.scene.modelRig[mi] >= 0, L.scene.shapeTexture[mi][si], L.scene.textures));
        app.models.push_back(std::move(shapes));
    }
    if (app.uploadedTextures == L.images.size() && app.uploadedModels == L.scene.models.size()) {
        app.indoorWater.upload(L.water);
        L.images.clear();
        L.images.shrink_to_fit();
        std::memcpy(app.player, L.hasSpawnOverride ? L.spawnPos : L.scene.spawn, sizeof(app.player));
        // el juego gira en sentido horario; aquí, antihorario
        app.playerYaw = -(L.hasSpawnOverride ? L.spawnYaw : L.scene.spawnYaw);
        float ground;
        if (L.collision.groundHeight(app.player[0], app.player[1], app.player[2] + 64, app.player[2] - 512, ground))
            app.player[2] = ground;
        else if (L.hasSpawnOverride) {  // llegada sin suelo (estaciones de metro): al suelo más cercano
            const float fwd[2] = {std::sin(L.spawnYaw), std::cos(L.spawnYaw)};
            if (f3::findLanding(L.collision, app.player, fwd)) LOGI("llegada sin suelo: movido al más cercano");
        }
        app.velZ = 0;
        app.headToPlayer = true;
        app.ready = true;
        f3a::enterCell(app.esm, L.scene.cellEditorId);
        LOGI("celda lista en la GPU");
    }
}

// ---------------------------------------------------------------- EGL / OpenXR
bool initEgl(App& app) {
    app.display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    eglInitialize(app.display, nullptr, nullptr);
    const EGLint attribs[] = {EGL_RENDERABLE_TYPE, 0x40 /*EGL_OPENGL_ES3_BIT_KHR*/, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
                              EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
                              EGL_DEPTH_SIZE, 0, EGL_NONE};
    EGLint n = 0;
    if (!eglChooseConfig(app.display, attribs, &app.config, 1, &n) || n == 0) return false;
    const EGLint ctxAttribs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    app.context = eglCreateContext(app.display, app.config, EGL_NO_CONTEXT, ctxAttribs);
    const EGLint pb[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
    app.surface = eglCreatePbufferSurface(app.display, app.config, pb);
    return app.context != EGL_NO_CONTEXT && eglMakeCurrent(app.display, app.surface, app.surface, app.context);
}

// Tiempos de GPU y fotogramas perdidos, de los contadores que ofrezca el sistema
void initMetrics(App& app) {
    App::Metrics& M = app.metrics;
    if (!M.on) return;
    M.on = false;
    PFN_xrEnumeratePerformanceMetricsCounterPathsMETA list = nullptr;
    PFN_xrSetPerformanceMetricsStateMETA set = nullptr;
    xrGetInstanceProcAddr(app.instance, "xrEnumeratePerformanceMetricsCounterPathsMETA", (PFN_xrVoidFunction*)&list);
    xrGetInstanceProcAddr(app.instance, "xrSetPerformanceMetricsStateMETA", (PFN_xrVoidFunction*)&set);
    xrGetInstanceProcAddr(app.instance, "xrQueryPerformanceMetricsCounterMETA", (PFN_xrVoidFunction*)&M.query);
    if (!list || !set || !M.query) return;
    uint32_t n = 0;
    if (XR_FAILED(list(app.instance, 0, &n, nullptr))) return;
    std::vector<XrPath> paths(n);
    if (XR_FAILED(list(app.instance, n, &n, paths.data()))) return;
    const std::pair<const char*, const char*> want[] = {{"app/cpu_frametime", "CPU app"}, {"app/gpu_frametime", "GPU app"},
        {"compositor/gpu_frametime", "GPU sistema"}, {"compositor/dropped_frame_count", "perdidos"},
        {"device/cpu_utilization_average", "uso CPU"}, {"device/gpu_utilization", "uso GPU"},
        {"compositor/spacewarp_mode", "SpaceWarp"}};
    for (uint32_t i = 0; i < n; ++i) {
        char text[XR_MAX_PATH_LENGTH];
        uint32_t len = 0;
        if (XR_FAILED(xrPathToString(app.instance, paths[i], sizeof text, &len, text))) continue;
        const std::string s = text;
        for (const auto& [end, label] : want) {
            const size_t k = std::strlen(end);
            if (M.count < M.counters.size() && s.size() > k && s.compare(s.size() - k, k, end) == 0) {
                if (!std::strcmp(end, "app/gpu_frametime")) M.gpu = int(M.count);
                M.counters[M.count].path = paths[i];
                M.counters[M.count++].label = label;
            }
        }
    }
    XrPerformanceMetricsStateMETA st{XR_TYPE_PERFORMANCE_METRICS_STATE_META};
    st.enabled = XR_TRUE;
    M.on = M.count && XR_SUCCEEDED(set(app.session, &st));
    LOGI("contadores del sistema: %u, se leen %zu%s", n, M.count, M.on ? "" : " (apagados)");
}

// Con SpaceWarp, quitada: la profundidad de una imagen con foveación no se puede leer después
void setFoveation(App& app, bool on) {
    if (!app.foveation || app.foveated == on) return;
    app.foveated = on;
    XrSwapchainStateFoveationFB st{XR_TYPE_SWAPCHAIN_STATE_FOVEATION_FB};
    st.profile = on ? app.foveationOn : app.foveationOff;
    if (XR_FAILED(app.updateSwapchain(app.swapchain.handle, (XrSwapchainStateBaseHeaderFB*)&st))) app.foveation = false;
}

bool hasGlExtension(const char* name) {
    GLint n = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &n);
    for (GLint i = 0; i < n; ++i)
        if (const auto* e = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, GLuint(i))); e && !std::strcmp(e, name)) return true;
    return false;
}

bool initXr(App& app) {
    PFN_xrInitializeLoaderKHR initLoader = nullptr;
    xrGetInstanceProcAddr(XR_NULL_HANDLE, "xrInitializeLoaderKHR", (PFN_xrVoidFunction*)&initLoader);
    if (initLoader) {
        XrLoaderInitInfoAndroidKHR li{XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR};
        li.applicationVM = app.android->activity->vm;
        li.applicationContext = app.android->activity->clazz;
        initLoader((const XrLoaderInitInfoBaseHeaderKHR*)&li);
    }
    // Foveación fija (XR_FB_foveation): menos resolución en los bordes de la imagen, si el sistema la tiene
    bool rates = false, levels = false;  // elegir los Hz de la pantalla y pedir más a la GPU (display_rate.h)
    std::vector<const char*> exts = {XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME, XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME};
    {
        uint32_t n = 0;
        xrEnumerateInstanceExtensionProperties(nullptr, 0, &n, nullptr);
        std::vector<XrExtensionProperties> props(n, {XR_TYPE_EXTENSION_PROPERTIES});
        xrEnumerateInstanceExtensionProperties(nullptr, n, &n, props.data());
        auto has = [&](const char* name) {
            for (const auto& p : props)
                if (!std::strcmp(p.extensionName, name)) return true;
            return false;
        };
        if (has(XR_FB_SWAPCHAIN_UPDATE_STATE_EXTENSION_NAME) && has(XR_FB_FOVEATION_EXTENSION_NAME) &&
            has(XR_FB_FOVEATION_CONFIGURATION_EXTENSION_NAME)) {
            exts.push_back(XR_FB_SWAPCHAIN_UPDATE_STATE_EXTENSION_NAME);
            exts.push_back(XR_FB_FOVEATION_EXTENSION_NAME);
            exts.push_back(XR_FB_FOVEATION_CONFIGURATION_EXTENSION_NAME);
            app.foveation = true;
        }
        app.spaceWarp = has(XR_FB_SPACE_WARP_EXTENSION_NAME);
        if (app.spaceWarp) exts.push_back(XR_FB_SPACE_WARP_EXTENSION_NAME);
        app.metrics.on = has(XR_META_PERFORMANCE_METRICS_EXTENSION_NAME);
        if (app.metrics.on) exts.push_back(XR_META_PERFORMANCE_METRICS_EXTENSION_NAME);
        rates = has(XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME), levels = has(XR_EXT_PERFORMANCE_SETTINGS_EXTENSION_NAME);
        if (rates) exts.push_back(XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME);
        if (levels) exts.push_back(XR_EXT_PERFORMANCE_SETTINGS_EXTENSION_NAME);
        HandInput::get().wanted(has, exts);  // jugar sin mandos
    }
    XrInstanceCreateInfoAndroidKHR android{XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR};
    android.applicationVM = app.android->activity->vm;
    android.applicationActivity = app.android->activity->clazz;
    XrInstanceCreateInfo ci{XR_TYPE_INSTANCE_CREATE_INFO};
    ci.next = &android;
    std::strcpy(ci.applicationInfo.applicationName, "F3Quest");
    ci.applicationInfo.applicationVersion = 1;
    std::strcpy(ci.applicationInfo.engineName, "F3Quest");
    ci.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 34);
    ci.enabledExtensionCount = uint32_t(exts.size());
    ci.enabledExtensionNames = exts.data();
    if (!xrOk(xrCreateInstance(&ci, &app.instance), "xrCreateInstance")) return false;

    XrSystemGetInfo sg{XR_TYPE_SYSTEM_GET_INFO};
    sg.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    if (!xrOk(xrGetSystem(app.instance, &sg, &app.system), "xrGetSystem")) return false;

    PFN_xrGetOpenGLESGraphicsRequirementsKHR getReq = nullptr;
    xrGetInstanceProcAddr(app.instance, "xrGetOpenGLESGraphicsRequirementsKHR", (PFN_xrVoidFunction*)&getReq);
    XrGraphicsRequirementsOpenGLESKHR req{XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_ES_KHR};
    getReq(app.instance, app.system, &req);

    if (!initEgl(app)) { LOGE("EGL falló"); return false; }

    XrGraphicsBindingOpenGLESAndroidKHR gb{XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR};
    gb.display = app.display;
    gb.config = app.config;
    gb.context = app.context;
    XrSessionCreateInfo sci{XR_TYPE_SESSION_CREATE_INFO};
    sci.next = &gb;
    sci.systemId = app.system;
    if (!xrOk(xrCreateSession(app.instance, &sci, &app.session), "xrCreateSession")) return false;

    initMetrics(app);
    HandInput::get().init(app.instance, app.system, app.session);
    app.rate.init(app.instance, app.session, rates, levels);
    {
        std::string list;
        for (float hz : app.rate.offered) list += " " + std::to_string(int(std::lround(hz)));
        LOGI("pantalla: a %.0f Hz; puede ir a%s", double(app.rate.current()), list.empty() ? " (no lo dice)" : list.c_str());
    }

    // Espacio STAGE: el origen está en el suelo, en el centro del área de juego
    XrReferenceSpaceCreateInfo rs{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_STAGE;
    rs.poseInReferenceSpace.orientation.w = 1;
    if (XR_FAILED(xrCreateReferenceSpace(app.session, &rs, &app.space))) {
        rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
        rs.poseInReferenceSpace.position.y = -1.6f;
        xrCreateReferenceSpace(app.session, &rs, &app.space);
    }

    uint32_t nViews = 0;
    xrEnumerateViewConfigurationViews(app.instance, app.system, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 0, &nViews, nullptr);
    app.viewConfigs.assign(nViews, {XR_TYPE_VIEW_CONFIGURATION_VIEW});
    xrEnumerateViewConfigurationViews(app.instance, app.system, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, nViews, &nViews, app.viewConfigs.data());

    // Formato sRGB para que la conversión de color sea correcta
    uint32_t nFmt = 0;
    xrEnumerateSwapchainFormats(app.session, 0, &nFmt, nullptr);
    std::vector<int64_t> fmts(nFmt);
    xrEnumerateSwapchainFormats(app.session, nFmt, &nFmt, fmts.data());
    int64_t format = fmts.empty() ? GL_RGBA8 : fmts[0];
    for (int64_t f : fmts)
        if (f == GL_SRGB8_ALPHA8) format = f;

    if (nViews < 2) { LOGE("las gafas no dan dos ojos"); return false; }
    {
        Swapchain& sc = app.swapchain;
        XrSwapchainCreateInfo ci2{XR_TYPE_SWAPCHAIN_CREATE_INFO};
        ci2.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
        ci2.format = format;
        ci2.sampleCount = 1;
        ci2.width = std::max(app.viewConfigs[0].recommendedImageRectWidth, app.viewConfigs[1].recommendedImageRectWidth);
        ci2.height = std::max(app.viewConfigs[0].recommendedImageRectHeight, app.viewConfigs[1].recommendedImageRectHeight);
        ci2.faceCount = 1;
        ci2.arraySize = 2;
        ci2.mipCount = 1;
        auto create = [&](Swapchain& s) {
            if (!xrOk(xrCreateSwapchain(app.session, &ci2, &s.handle), "xrCreateSwapchain")) return false;
            s.format = GLenum(format);
            s.width = int32_t(ci2.width);
            s.height = int32_t(ci2.height);
            uint32_t nImg = 0;
            xrEnumerateSwapchainImages(s.handle, 0, &nImg, nullptr);
            s.images.assign(nImg, {XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR});
            xrEnumerateSwapchainImages(s.handle, nImg, &nImg, (XrSwapchainImageBaseHeader*)s.images.data());
            return !s.images.empty();
        };
        if (!create(sc)) return false;
        const char* dir = app.android->activity->externalDataPath;
        auto flag = [dir](const char* name) {
            if (!dir) return false;
            FILE* f = std::fopen((std::string(dir) + "/" + name).c_str(), "rb");
            if (!f) return false;
            std::fclose(f);
            return true;
        };
        auto& stereo = f3x::Stereo::get();
        const bool disabled = flag("sin_multivista");
        using G = f3::GameOptions;
        if (app.options.load(optionsPath(app))) LOGI("ajustes: leídos");
        fxgl::topSharpness = app.options.anisotropy();
        app.exterior.setObjectTextureSize(app.options.objectTextureSize());
        f3::bakedSkinSize = app.options.objectTextureSize();
        LOGI("texturas: %s, objetos hasta %d y filtrado %.0fx", app.options.highTextures() ? "altas" : "normales", app.options.objectTextureSize(),
             double(app.options.anisotropy()));
        const bool quality = !disabled && app.options.renderMode == G::Quality;
        app.activeRenderMode = disabled ? G::Custom : quality ? G::BothEyes : app.options.renderMode;
        // Quality: se pinta como Performance 2, con relieve y brillo. Antes de leer ningún modelo y de montar los shaders
        fxgl::relief = f3::nifRelief = quality;
        if (quality) f3::reliefBlocks = hasGlExtension("GL_EXT_texture_compression_s3tc");
        f3::colorBlocks = hasGlExtension("GL_EXT_texture_compression_s3tc") && hasGlExtension("GL_EXT_texture_compression_s3tc_srgb");
        LOGI("modo Quality: %s", !quality ? "no" : f3::reliefBlocks ? "sí, con los relieves en bloques" : "sí, con los relieves descomprimidos");
        stereo.init(!disabled && app.activeRenderMode != G::Performance, sc.images[0].image, sc.width, sc.height);
        if (app.activeRenderMode == G::BothEyes && !stereo.enableMultiviewDepth(sc.images[0].image, sc.width, sc.height)) {
            // Estas gafas no pueden: como en Performance
            LOGI("ojos: los dos a la vez con suavizado y SpaceWarp, no; se pinta como en Performance");
            app.activeRenderMode = G::Performance;
            stereo.init(false, sc.images[0].image, sc.width, sc.height);
        }
        if (app.activeRenderMode == G::Performance) stereo.enableEyeResolve(sc.width, sc.height, GLenum(format));
        app.smaller.clear();
        app.fixedScale = flag("resolucion_80") ? 0.8f : 0.0f;
        if (quality && app.activeRenderMode == G::BothEyes)
            for (float scale : f3::RenderScale::kWhole) {
                const auto r = f3::RenderScale::rect(sc.width, sc.height, scale);
                ci2.width = uint32_t(r.w), ci2.height = uint32_t(r.h);
                Swapchain s;
                s.scale = scale;
                if (create(s) && stereo.fits(s.images[0].image)) { app.smaller.push_back(std::move(s)); continue; }
                if (s.handle != XR_NULL_HANDLE) xrDestroySwapchain(s.handle);
                for (Swapchain& made : app.smaller) xrDestroySwapchain(made.handle);  // o todos los tamaños, o ninguno
                app.smaller.clear();
                break;
            }
        std::string sizes;
        for (const Swapchain& s : app.smaller) sizes += " " + std::to_string(s.width) + "x" + std::to_string(s.height);
        LOGI("resolución con SpaceWarp: %s%s", app.smaller.empty() ? "siempre entera" : "imágenes más pequeñas de", sizes.c_str());
    }
    // Foveación alta y dinámica: el sistema la sube hasta ese nivel solo cuando la GPU va justa
    if (app.foveation) {
        PFN_xrCreateFoveationProfileFB createProfile = nullptr;
        xrGetInstanceProcAddr(app.instance, "xrCreateFoveationProfileFB", (PFN_xrVoidFunction*)&createProfile);
        xrGetInstanceProcAddr(app.instance, "xrUpdateSwapchainFB", (PFN_xrVoidFunction*)&app.updateSwapchain);
        XrFoveationLevelProfileCreateInfoFB level{XR_TYPE_FOVEATION_LEVEL_PROFILE_CREATE_INFO_FB};
        level.level = XR_FOVEATION_LEVEL_HIGH_FB;
        level.verticalOffset = 0;
        level.dynamic = XR_FOVEATION_DYNAMIC_LEVEL_ENABLED_FB;
        XrFoveationProfileCreateInfoFB pci{XR_TYPE_FOVEATION_PROFILE_CREATE_INFO_FB};
        pci.next = &level;
        app.foveation = createProfile && app.updateSwapchain && XR_SUCCEEDED(createProfile(app.session, &pci, &app.foveationOn));
        level.level = XR_FOVEATION_LEVEL_NONE_FB;
        level.dynamic = XR_FOVEATION_DYNAMIC_DISABLED_FB;
        if (app.foveation && XR_FAILED(createProfile(app.session, &pci, &app.foveationOff))) app.spaceWarp = false;
        setFoveation(app, true);
        LOGI("foveación fija: %s", app.foveation ? "alta y dinámica" : "no se pudo poner");
    }
    if (app.spaceWarp)
        app.spaceWarp = f3x::SpaceWarp::get().init(app.instance, app.system, app.session, fmts, app.swapchain.width, app.swapchain.height);
    else LOGI("SpaceWarp: estas gafas no lo tienen");

    // Controles: stick izquierdo para andar, derecho para girar
    XrActionSetCreateInfo as{XR_TYPE_ACTION_SET_CREATE_INFO};
    std::strcpy(as.actionSetName, "juego");
    std::strcpy(as.localizedActionSetName, "Game");
    xrCreateActionSet(app.instance, &as, &app.actionSet);
    XrActionCreateInfo ac{XR_TYPE_ACTION_CREATE_INFO};
    ac.actionType = XR_ACTION_TYPE_VECTOR2F_INPUT;
    std::strcpy(ac.actionName, "andar");
    std::strcpy(ac.localizedActionName, "Move");
    xrCreateAction(app.actionSet, &ac, &app.moveAction);
    std::strcpy(ac.actionName, "girar");
    std::strcpy(ac.localizedActionName, "Turn");
    xrCreateAction(app.actionSet, &ac, &app.turnAction);
    // Activar (puertas): A, como en la consola. Saltar: B. Disparar: gatillo derecho.
    xrStringToPath(app.instance, "/user/hand/right", &app.rightHand);
    xrStringToPath(app.instance, "/user/hand/left", &app.handPath[0]);
    xrStringToPath(app.instance, "/user/hand/right", &app.handPath[1]);
    ac.actionType = XR_ACTION_TYPE_BOOLEAN_INPUT;
    std::strcpy(ac.actionName, "usar");
    std::strcpy(ac.localizedActionName, "Activate");
    xrCreateAction(app.actionSet, &ac, &app.useAction);
    std::strcpy(ac.actionName, "saltar");
    std::strcpy(ac.localizedActionName, "Jump");
    xrCreateAction(app.actionSet, &ac, &app.jumpAction);
    std::strcpy(ac.actionName, "disparar");
    std::strcpy(ac.localizedActionName, "Fire");
    xrCreateAction(app.actionSet, &ac, &app.fireAction);
    std::strcpy(ac.actionName, "agacharse");
    std::strcpy(ac.localizedActionName, "Sneak");
    xrCreateAction(app.actionSet, &ac, &app.crouchAction);
    std::strcpy(ac.actionName, "vats");
    std::strcpy(ac.localizedActionName, "V.A.T.S.");
    xrCreateAction(app.actionSet, &ac, &app.vatsAction);
    ac.actionType = XR_ACTION_TYPE_VIBRATION_OUTPUT;
    ac.countSubactionPaths = 2;
    ac.subactionPaths = app.handPath;
    std::strcpy(ac.actionName, "vibrar");
    std::strcpy(ac.localizedActionName, "Vibrate");
    xrCreateAction(app.actionSet, &ac, &app.hapticAction);
    ac.countSubactionPaths = 1;
    ac.subactionPaths = &app.rightHand;
    ac.actionType = XR_ACTION_TYPE_POSE_INPUT;
    std::strcpy(ac.actionName, "apuntar");
    std::strcpy(ac.localizedActionName, "Aim");
    xrCreateAction(app.actionSet, &ac, &app.aimAction);
    ac.actionType = XR_ACTION_TYPE_BOOLEAN_INPUT;
    std::strcpy(ac.actionName, "correr");
    std::strcpy(ac.localizedActionName, "Run or walk");
    xrCreateAction(app.actionSet, &ac, &app.runAction);
    XrPath rightAim, bClick, rightStickClick;
    xrStringToPath(app.instance, "/user/hand/right/input/thumbstick/click", &rightStickClick);
    XrPath leftStickClick;
    xrStringToPath(app.instance, "/user/hand/left/input/thumbstick/click", &leftStickClick);
    xrStringToPath(app.instance, "/user/hand/right/input/aim/pose", &rightAim);
    xrStringToPath(app.instance, "/user/hand/right/input/b/click", &bClick);
    XrPath profile, leftStick, rightStick, rightTrigger, aClick, rightHaptic, leftHaptic;
    xrStringToPath(app.instance, "/interaction_profiles/oculus/touch_controller", &profile);
    xrStringToPath(app.instance, "/user/hand/left/input/thumbstick", &leftStick);
    xrStringToPath(app.instance, "/user/hand/right/input/thumbstick", &rightStick);
    xrStringToPath(app.instance, "/user/hand/right/input/trigger/value", &rightTrigger);
    xrStringToPath(app.instance, "/user/hand/right/input/a/click", &aClick);
    xrStringToPath(app.instance, "/user/hand/right/output/haptic", &rightHaptic);
    xrStringToPath(app.instance, "/user/hand/left/output/haptic", &leftHaptic);
    std::vector<XrActionSuggestedBinding> b = {{app.moveAction, leftStick}, {app.turnAction, rightStick},
                                               {app.useAction, aClick}, {app.fireAction, rightTrigger},
                                               {app.jumpAction, bClick}, {app.crouchAction, leftStickClick},
                                               {app.hapticAction, rightHaptic}, {app.hapticAction, leftHaptic}, {app.aimAction, rightAim},
                                               {app.runAction, rightStickClick}};
    {
        XrPath leftTrigger;
        xrStringToPath(app.instance, "/user/hand/left/input/trigger/value", &leftTrigger);
        b.push_back({app.vatsAction, leftTrigger});
    }
    // Cuerpo: pose de agarre de las dos manos (los brazos van a los mandos)
    ac.actionType = XR_ACTION_TYPE_POSE_INPUT;
    ac.countSubactionPaths = 2;
    ac.subactionPaths = app.handPath;
    std::strcpy(ac.actionName, "manos");
    std::strcpy(ac.localizedActionName, "Hands");
    xrCreateAction(app.actionSet, &ac, &app.handPoseAction);
    ac.countSubactionPaths = 0;
    ac.subactionPaths = nullptr;
    ac.actionType = XR_ACTION_TYPE_BOOLEAN_INPUT;
    std::strcpy(ac.actionName, "agarrar");
    std::strcpy(ac.localizedActionName, "Grab");
    xrCreateAction(app.actionSet, &ac, &app.grabAction);
    {
        // Dedos: acciones con las dos manos como subacción
        ac.countSubactionPaths = 2;
        ac.subactionPaths = app.handPath;
        ac.actionType = XR_ACTION_TYPE_FLOAT_INPUT;
        std::strcpy(ac.actionName, "dedo_indice");
        std::strcpy(ac.localizedActionName, "Index finger");
        xrCreateAction(app.actionSet, &ac, &app.fingerIndexAction);
        std::strcpy(ac.actionName, "dedos_grip");
        std::strcpy(ac.localizedActionName, "Grip fingers");
        xrCreateAction(app.actionSet, &ac, &app.fingerGripAction);
        ac.actionType = XR_ACTION_TYPE_BOOLEAN_INPUT;
        std::strcpy(ac.actionName, "dedo_indice_toque");
        std::strcpy(ac.localizedActionName, "Index on trigger");
        xrCreateAction(app.actionSet, &ac, &app.fingerIndexTouchAction);
        std::strcpy(ac.actionName, "pulgar_toque");
        std::strcpy(ac.localizedActionName, "Thumb on buttons");
        xrCreateAction(app.actionSet, &ac, &app.fingerThumbAction);
        ac.countSubactionPaths = 0;
        ac.subactionPaths = nullptr;
        const char* hands[2] = {"left", "right"};
        for (int h = 0; h < 2; ++h) {
            auto bind = [&](XrAction a, const char* input) {
                XrPath p;
                std::string s = std::string("/user/hand/") + hands[h] + "/input/" + input;
                xrStringToPath(app.instance, s.c_str(), &p);
                b.push_back({a, p});
            };
            bind(app.fingerIndexAction, "trigger/value");
            bind(app.fingerIndexTouchAction, "trigger/touch");
            bind(app.fingerGripAction, "squeeze/value");
            bind(app.fingerThumbAction, "thumbstick/touch");
            bind(app.fingerThumbAction, "thumbrest/touch");
            bind(app.fingerThumbAction, h == 0 ? "x/touch" : "a/touch");
            bind(app.fingerThumbAction, h == 0 ? "y/touch" : "b/touch");
        }
    }
    {
        XrPath gl, gr, rightSqueeze;
        xrStringToPath(app.instance, "/user/hand/left/input/grip/pose", &gl);
        xrStringToPath(app.instance, "/user/hand/right/input/grip/pose", &gr);
        xrStringToPath(app.instance, "/user/hand/right/input/squeeze/value", &rightSqueeze);
        b.push_back({app.handPoseAction, gl});
        b.push_back({app.handPoseAction, gr});
        b.push_back({app.grabAction, rightSqueeze});
    }
    pipboyCreateActions(app.pip, app.instance, app.session, app.actionSet, b);
    XrInteractionProfileSuggestedBinding sb{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
    sb.interactionProfile = profile;
    sb.suggestedBindings = b.data();
    sb.countSuggestedBindings = uint32_t(b.size());
    xrOk(xrSuggestInteractionProfileBindings(app.instance, &sb), "bindings");
    HandInput::get().createActions(app.instance, app.actionSet);
    XrSessionActionSetsAttachInfo at{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
    at.countActionSets = 1;
    at.actionSets = &app.actionSet;
    xrAttachSessionActionSets(app.session, &at);
    XrActionSpaceCreateInfo asi{XR_TYPE_ACTION_SPACE_CREATE_INFO};
    asi.action = app.aimAction;
    asi.subactionPath = app.rightHand;
    asi.poseInActionSpace.orientation.w = 1;
    xrCreateActionSpace(app.session, &asi, &app.aimSpace);
    for (int h = 0; h < 2; ++h) {
        asi.action = app.handPoseAction;
        asi.subactionPath = app.handPath[h];
        xrCreateActionSpace(app.session, &asi, &app.gripSpace[h]);
    }
    {
        HandInput::Actions& a = HandInput::get().actions;
        a.move = app.moveAction, a.turn = app.turnAction, a.use = app.useAction, a.jump = app.jumpAction, a.fire = app.fireAction;
        a.crouch = app.crouchAction, a.vats = app.vatsAction, a.grab = app.grabAction, a.squeeze = app.fingerGripAction;
        a.nav = app.pip.navAction, a.pan = app.pip.panAction, a.accept = app.pip.acceptAction, a.back = app.pip.backAction;
        a.tab = app.pip.tabAction, a.more = app.pip.moreAction, a.pause = app.pip.pauseAction, a.prev = app.pip.prevAction, a.next = app.pip.nextAction;
        a.left = app.handPath[0], a.gripPose = app.handPoseAction, a.pipHand = app.pip.handSpace, a.aim = app.aimSpace;
        for (int h = 0; h < 2; ++h) a.grip[h] = app.gripSpace[h], a.hands[h] = app.handPath[h];
    }

    // Shaders
    for (int level : {2, 1, 0}) {
        const bool effects = level > 0;
        fxgl::magic = level == 2;
        app.program = glCreateProgram();
        const GLuint v = compile(GL_VERTEX_SHADER, f3x::Stereo::get().vs(fxgl::expand(kVs, effects)).c_str());
        const GLuint f = compile(GL_FRAGMENT_SHADER, fxgl::expand(kFs, effects).c_str());
        glAttachShader(app.program, v);
        glAttachShader(app.program, f);
        glLinkProgram(app.program);
        glDeleteShader(v);
        glDeleteShader(f);
        GLint ok = 0;
        glGetProgramiv(app.program, GL_LINK_STATUS, &ok);
        if (ok) break;
        char log[1024] = "";
        glGetProgramInfoLog(app.program, sizeof(log), nullptr, log);
        LOGE("programa de interiores%s: %s", level == 2 ? " con todo (se sigue sin los efectos sobre personajes)" : effects ? " con efectos (se sigue sin ellos)" : "", log);
        if (effects) glDeleteProgram(app.program);
    }
    app.uMvp = glGetUniformLocation(app.program, "uMvp");
    app.uModel = glGetUniformLocation(app.program, "uModel");
    app.uAmbient = glGetUniformLocation(app.program, "uAmbient");
    app.uDirColor = glGetUniformLocation(app.program, "uDirColor");
    app.uDirVec = glGetUniformLocation(app.program, "uDirVec");
    app.uLightCount = glGetUniformLocation(app.program, "uLightCount");
    app.uLightPos = glGetUniformLocation(app.program, "uLightPos");
    app.uLightColor = glGetUniformLocation(app.program, "uLightColor");
    app.uLightRadius = glGetUniformLocation(app.program, "uLightRadius");
    app.lampUniforms.find(app.program), app.spotUniforms.find(app.program), app.mirrorUniforms.find(app.program);
    fxgl::Mirrors::get().reset();
    app.uTex = glGetUniformLocation(app.program, "uTex");
    app.uUnlit = glGetUniformLocation(app.program, "uUnlit");
    app.uAlphaRef = glGetUniformLocation(app.program, "uAlphaRef");
    app.uAlphaTop = glGetUniformLocation(app.program, "uAlphaTop");
    app.uMatAlpha = glGetUniformLocation(app.program, "uMatAlpha");
    app.uEmissive = glGetUniformLocation(app.program, "uEmissive");
    app.uGlow = glGetUniformLocation(app.program, "uGlow");
    app.uHasGlow = glGetUniformLocation(app.program, "uHasGlow");
    app.uRelief = glGetUniformLocation(app.program, "uRelief");
    app.uHasRelief = glGetUniformLocation(app.program, "uHasRelief");
    app.uGloss = glGetUniformLocation(app.program, "uGloss");
    app.uHasTex = glGetUniformLocation(app.program, "uHasTex");
    app.uEye = glGetUniformLocation(app.program, "uEye");
    app.uFogColor = glGetUniformLocation(app.program, "uFogColor");
    app.uFog = glGetUniformLocation(app.program, "uFog");
    app.uCine = glGetUniformLocation(app.program, "uCine");
    app.uExposureG = glGetUniformLocation(app.program, "uExposureG");
    app.uCellTint = glGetUniformLocation(app.program, "uCellTint");
    app.uOutdoors = glGetUniformLocation(app.program, "uOutdoors");
    app.uGrade = glGetUniformLocation(app.program, "uGrade");
    app.uGradeOff = glGetUniformLocation(app.program, "uGradeOff");
    glUseProgram(app.program);  // sin imagen hasta que se diga (a 0 se vería todo negro)
    glUniform4f(app.uCine, 1, 0.5f, 1, 1);
    glUniform4f(app.uCellTint, 1, 1, 1, 0);
    glUniform1i(app.uRelief, fxgl::kReliefUnit);
    app.mirrorUniforms.begin();
    glUniform1i(app.uOutdoors, 0);
    glUseProgram(0);
    app.uAdditive = glGetUniformLocation(app.program, "uAdditive");
    app.uSkinned = glGetUniformLocation(app.program, "uSkinned");
    f3x::BoneBuffer::link(app.program);
    f3x::BoneBuffer::get().init();
    pipboyInitGl(app.pip);
    app.game.initGl();
    app.title.initGl();
    app.loading.initGl();
    app.fxUniforms.find(app.program), app.magicUniforms.find(app.program);
    if (!app.particles.init()) LOGE("efectos: se sigue sin partículas");
    app.indoorWater.init();
    app.combat.initGl();
    app.raceMenu.initGl();
    return true;
}

void pollEvents(App& app) {
    XrEventDataBuffer ev{XR_TYPE_EVENT_DATA_BUFFER};
    while (xrPollEvent(app.instance, &ev) == XR_SUCCESS) {
        if (ev.type == XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING) {
            // El jugador ha centrado la vista: así como está ahora, los ojos a la altura del personaje
            app.recenterAt = std::max<XrTime>(1, reinterpret_cast<XrEventDataReferenceSpaceChangePending*>(&ev)->changeTime);
        } else if (ev.type == XR_TYPE_EVENT_DATA_DISPLAY_REFRESH_RATE_CHANGED_FB) {
            const auto* r = reinterpret_cast<XrEventDataDisplayRefreshRateChangedFB*>(&ev);
            LOGI("pantalla: de %.0f a %.0f Hz", double(r->fromDisplayRefreshRate), double(r->toDisplayRefreshRate));
        } else if (ev.type == XR_TYPE_EVENT_DATA_PERF_SETTINGS_EXT) {
            // 0: normal; 25: aviso; 75: ya baja el rendimiento
            const auto* p = reinterpret_cast<XrEventDataPerfSettingsEXT*>(&ev);
            LOGI("aviso de las gafas: %s, %s, de %d a %d", p->domain == XR_PERF_SETTINGS_DOMAIN_GPU_EXT ? "GPU" : "CPU",
                 p->subDomain == XR_PERF_SETTINGS_SUB_DOMAIN_THERMAL_EXT ? "calor" : "carga", int(p->fromLevel), int(p->toLevel));
        } else if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
            auto* sc = reinterpret_cast<XrEventDataSessionStateChanged*>(&ev);
            app.state = sc->state;
            if (app.state == XR_SESSION_STATE_READY) {
                XrSessionBeginInfo bi{XR_TYPE_SESSION_BEGIN_INFO};
                bi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                if (xrOk(xrBeginSession(app.session, &bi), "xrBeginSession")) app.running = true, app.rate.forget();
                app.eyes.recenter();  // se ha vuelto a poner las gafas, quizá en otra postura
                app.perf = App::Perf{};  // el rato en pausa no es un fotograma lento
                app.sessionPerf = App::SessionPerf{};
            } else if (app.state == XR_SESSION_STATE_STOPPING) {
                xrEndSession(app.session);
                app.running = false;
            } else if (app.state == XR_SESSION_STATE_EXITING || app.state == XR_SESSION_STATE_LOSS_PENDING) {
                app.running = false;
                ANativeActivity_finish(app.android->activity);
            }
        }
        ev = {XR_TYPE_EVENT_DATA_BUFFER};
    }
}

// Desde dónde se pinta y se oye: el jugador o, en V.A.T.S., la cámara que sigue la bala (setBulletView)
struct ViewPlace { float pos[3], yaw; };
ViewPlace viewPlace(const App& app) {
    if (app.bulletOn) return {{app.bulletFloor[0], app.bulletFloor[1], app.bulletFloor[2]}, app.bulletYaw};
    return {{app.player[0], app.player[1], app.player[2] + app.heightOffset - app.crouchView}, app.playerYaw};
}

// Mundo del juego (Z arriba, unidades) -> espacio STAGE (Y arriba, metros), con el jugador en el origen
Mat4 worldToStage(const App& app) {
    const ViewPlace v = viewPlace(app);
    Mat4 t = Mat4::identity();
    for (int k = 0; k < 3; ++k) t.m[12 + k] = -v.pos[k];
    float c = std::cos(-v.yaw), s = std::sin(-v.yaw);
    Mat4 rz = Mat4::identity();
    rz.m[0] = c; rz.m[1] = s; rz.m[4] = -s; rz.m[5] = c;
    // Ejes: x -> x, z (arriba) -> y, y (adelante) -> -z
    Mat4 axes{};
    float k = 1.0f / kUnitsPerMeter;
    axes.m[0] = k;    // x
    axes.m[6] = -k;   // y del juego -> -z
    axes.m[9] = k;    // z del juego -> y
    axes.m[15] = 1;
    // Con yaw = 0 el jugador mira hacia +Y del juego, que pasa a ser -Z (adelante) en OpenXR
    return axes * rz * t;
}

// Punto del espacio STAGE (metros, Y arriba) -> mundo del juego. Inversa de worldToStage.
void stageToWorld(const App& app, const XrVector3f& s, float out[3]) {
    float ax = s.x * kUnitsPerMeter, ay = -s.z * kUnitsPerMeter, az = s.y * kUnitsPerMeter;
    const ViewPlace v = viewPlace(app);
    float c = std::cos(v.yaw), sn = std::sin(v.yaw);
    out[0] = v.pos[0] + c * ax - sn * ay;
    out[1] = v.pos[1] + sn * ax + c * ay;
    out[2] = v.pos[2] + az;
}

// Cámara que sigue la bala: solo cambia desde dónde se pinta y se oye este fotograma, del final de lo que mueve al jugador al
// final de pintar. El jugador (sitio, giro y altura) no se toca, así que al apagarse está donde estaba. Con cada bala la
// sala se encara al tiro una vez, en negro; desde ahí la cabeza va libre
void setBulletView(App& app, bool on, float headYaw, const XrVector3f& headPos) {
    app.bulletOn = on && app.systemsUp && app.combat.combat()->bulletView().on;
    if (!app.bulletOn) return;
    const f3::CombatWorld::BulletView& v = app.combat.combat()->bulletView();
    if (app.bulletShot != v.shot) {
        app.bulletShot = v.shot;
        app.bulletHead = headPos;
        app.bulletHeadYaw = headYaw;
    }
    const float head[3] = {app.bulletHead.x, app.bulletHead.y, app.bulletHead.z};
    f3::CombatWorld::bulletRoom(v, head, app.bulletHeadYaw, app.bulletFloor, app.bulletYaw);
}

// Talla del personaje: la del guion (SetScale) por la de su raza (de niño, más bajo)
float playerSize(const App& app) { return app.playerScale * (app.game.active() ? app.bodyHeight : 1.0f); }

// Oyente: la cabeza (punto medio de los ojos) y su orientación, pasadas al mundo del juego
void updateAudio(App& app, const XrPosef& head, float dt) {
    // En el exterior no hay celda interior montada (ready es false): sin mirarlo, el oyente se quedaba donde estuvo
    // en el último interior y fuera no se oía nada que tenga sitio (voces, pasos, puertas, disparos)
    if (app.ready || app.exterior.active()) {
        auto rot = [](const XrQuaternionf& q, float x, float y, float z, float out[3]) {
            // v' = v + 2w(q×v) + 2q×(q×v)
            float cx = q.y * z - q.z * y, cy = q.z * x - q.x * z, cz = q.x * y - q.y * x;
            float ccx = q.y * cz - q.z * cy, ccy = q.z * cx - q.x * cz, ccz = q.x * cy - q.y * cx;
            out[0] = x + 2 * (q.w * cx + ccx);
            out[1] = y + 2 * (q.w * cy + ccy);
            out[2] = z + 2 * (q.w * cz + ccz);
        };
        // STAGE (Y arriba, -Z adelante) -> juego (Z arriba, +Y adelante con yaw 0), girado por el jugador
        const float yaw = viewPlace(app).yaw, c = std::cos(yaw), sn = std::sin(yaw);
        auto toWorld = [&](const float v[3], float out[3]) {
            float ax = v[0], ay = -v[2], az = v[1];
            out[0] = c * ax - sn * ay;
            out[1] = sn * ax + c * ay;
            out[2] = az;
        };
        float f[3], u[3], fw[3], uw[3], pos[3];
        rot(head.orientation, 0, 0, -1, f);
        rot(head.orientation, 0, 1, 0, u);
        toWorld(f, fw);
        toWorld(u, uw);
        stageToWorld(app, head.position, pos);
        f3a::listener(pos, fw, uw);
    }
    f3a::update(dt);
}

void haptic(App& app, float amplitude, int ms, int hand = 1) {  // 0: izquierda, 1: derecha
    XrHapticVibration v{XR_TYPE_HAPTIC_VIBRATION};
    v.amplitude = amplitude;
    v.duration = XrDuration(ms) * 1000000;
    v.frequency = XR_FREQUENCY_UNSPECIFIED;
    XrHapticActionInfo hi{XR_TYPE_HAPTIC_ACTION_INFO};
    hi.action = app.hapticAction;
    hi.subactionPath = app.handPath[hand];
    xrApplyHapticFeedback(app.session, &hi, reinterpret_cast<const XrHapticBaseHeader*>(&v));
}

// Puerta normal: se abre o se cierra con su animación, y choca donde se la ve. Si su modelo no trae animación,
// desaparece y deja pasar. instant: ya estaba así (al cargar una partida o volver a la celda), sin moverse ni sonar.
void setDoorOpen(App& app, f3::Door& door, bool open, bool instant = false) {
    if (door.open == open) return;
    f3::CellScene& sc = app.loaded->scene;
    door.open = open;
    if (!instant) f3a::door(door.baseId, door.placement >= 0 ? sc.placements[size_t(door.placement)].center : door.pos, door.open);
    app.doorAnim.setOpen(sc, app.loaded->collision, door.placement, door.open, instant);
}

// Cruza una puerta con destino. En una partida lo decide el mundo (guion de la puerta, llave) y él mueve al jugador.
// Devuelve false si no hay partida: la puerta se cruza sin más.
bool gameCrossDoor(App& app, const f3::Door& d, const float center[3]) {
    if (!app.game.active()) return false;
    uint32_t base = d.baseId;
    float c[3] = {center[0], center[1], center[2]};
    if (app.game.crossDoor(d.refId)) f3a::door(base, c, true);
    else if (!app.game.menuOpen()) haptic(app, 0.8f, 250);  // cerrada con llave, o su guion no deja
    return true;
}

// En la partida de un amigo. Las puertas sin destino las abre en las dos partidas (friend_use.cpp)
bool visiting(const App& app) { return app.help.visit().away(); }
void visitDoor(App& app, uint32_t door) {
    if (app.game.world() && app.game.world()->visitLock(door)) return haptic(app, 0.5f, 60);  // con llave: a abrírsela
    if (app.game.world() && app.game.world()->partyDoor(door)) return haptic(app, 0.5f, 60);  // en la campaña, se le pregunta al anfitrión
    app.game.notify(f3::help_text::kDoor);
    haptic(app, 0.8f, 250);
}

void useDoor(App& app, const f3::Door& d) {
    LOGI("puerta %08X '%s' -> %s%s", d.refId, d.name.c_str(), d.destCell.c_str(), d.inaccessible ? " (inaccesible)" : "");
    if (d.inaccessible) {
        haptic(app, 0.8f, 250);  // zumbido largo: no se puede
        return;
    }
    if (!d.teleport) {
        // En una partida decide el mundo (su guion, si está cerrada con llave) y la abre con onSetOpenState
        if (!app.game.active() || !app.game.activate(d.refId))
            setDoorOpen(app, const_cast<f3::Door&>(d), !d.open);
        haptic(app, 0.5f, 60);
        return;
    }
    const f3::CellScene& sc = app.loaded->scene;
    if (app.coop.guest() && f3::BsaArchive::normalize(d.destCell) != f3::BsaArchive::normalize(sc.cellEditorId)) {
        app.coop.doorRefused();  // el invitado va donde vaya el anfitrión
        haptic(app, 0.8f, 250);
        return;
    }
    const bool within = d.destInterior && f3::BsaArchive::normalize(d.destCell) == f3::BsaArchive::normalize(sc.cellEditorId);
    if (visiting(app)) {  // de visita se va detrás del amigo; dentro del mismo sitio, libre si no está cerrada con llave
        if (!within || (app.game.world() && app.game.world()->visitLock(d.refId))) return visitDoor(app, d.refId);
    } else if (gameCrossDoor(app, d, d.placement >= 0 ? sc.placements[size_t(d.placement)].center : d.pos)) return;
    if (!d.destInterior && d.destWorld) {
        f3a::door(d.baseId, d.placement >= 0 ? sc.placements[size_t(d.placement)].center : d.pos, true);
        float pos[3];
        std::memcpy(pos, d.destPos, sizeof(pos));
        enterExterior(app, d.destWorld, "", pos, d.destRot[2], false);  // d deja de ser válida aquí
        return;
    }
    if (d.destCell.empty() || !d.destInterior) {
        LOGI("destino desconocido: todavía no se puede");
        haptic(app, 0.8f, 250);  // zumbido largo: no disponible
        return;
    }
    if (f3::BsaArchive::normalize(d.destCell) == f3::BsaArchive::normalize(sc.cellEditorId)) {
        // Misma celda: solo moverse
        std::memcpy(app.player, d.destPos, sizeof(app.player));
        app.playerYaw = -d.destRot[2];
        float ground;
        if (app.loaded->collision.groundHeight(app.player[0], app.player[1], app.player[2] + 64, app.player[2] - 512, ground))
            app.player[2] = ground;
        else {
            const float fwd[2] = {std::sin(d.destRot[2]), std::cos(d.destRot[2])};
            f3::findLanding(app.loaded->collision, app.player, fwd);
        }
        app.velZ = 0;
        app.headToPlayer = true;
        app.aimedDoor = -1;
        return;
    }
    f3a::door(d.baseId, d.placement >= 0 ? sc.placements[size_t(d.placement)].center : d.pos, true);
    float pos[3];
    std::memcpy(pos, d.destPos, sizeof(pos));
    std::string cell = d.destCell;
    float yaw = d.destRot[2];
    changeCell(app, cell, pos, yaw);  // d deja de ser válida aquí
}

// Puerta en el exterior: se abre en el sitio, lleva a un interior o a otro punto del mundo
void useExteriorDoor(App& app, f3x::ExteriorView::DoorRef ref) {
    const f3::Door* d = app.exterior.door(ref);
    if (!d) return;
    LOGI("puerta %08X '%s' -> %s%s", d->refId, d->name.c_str(), d->destCell.c_str(), d->inaccessible ? " (inaccesible)" : "");
    if (d->inaccessible) {
        haptic(app, 0.8f, 250);
        return;
    }
    if (!d->teleport) {
        if (app.game.active() && app.game.activate(d->refId)) {  // su guion, la llave; abre con onSetOpenState
            haptic(app, 0.5f, 60);
            return;
        }
        f3a::door(d->baseId, d->pos, !d->open);
        app.exterior.toggleDoor(ref);
        haptic(app, 0.5f, 60);
        return;
    }
    if (app.coop.guest()) {
        app.coop.doorRefused();
        haptic(app, 0.8f, 250);
        return;
    }
    if (visiting(app)) return visitDoor(app, d->refId);
    if (gameCrossDoor(app, *d, d->pos)) return;
    if (d->destInterior || d->destWorld) f3a::door(d->baseId, d->pos, true);
    float pos[3];
    std::memcpy(pos, d->destPos, sizeof(pos));
    float yaw = d->destRot[2];
    if (d->destInterior && !d->destCell.empty()) {
        std::string cell = d->destCell;
        changeCell(app, cell, pos, yaw);  // para el exterior antes de cargar
    } else if (d->destWorld) {
        enterExterior(app, d->destWorld, "", pos, yaw, false);
    } else {
        haptic(app, 0.8f, 250);
    }
}

// Hay algo delante del juego que se queda con los botones
bool menuInFront(App& app) {
    return app.title.active() || app.loading.active() || app.video.active() || app.raceMenu.isOpen() || pipboyCapturesInput(app.pip) ||
           app.game.menuOpen() || (app.systemsUp && app.combat.vatsActive());
}

// Las pistas de los gestos junto a cada mano, con el cuerpo ya colocado (elbow y wrist, en STAGE). Lo aprendido va con los ajustes
void updateHandHints(App& app, const float elbow[2][3], const float wrist[2][3], const float eye[3]) {
    const HandInput& hands = HandInput::get();
    if (f3::GameWorld* w = app.game.world()) w->freeHands = hands.on();
    f3::CombatWorld* c = app.systemsUp ? app.combat.combat() : nullptr;
    f3::HandHintsInput in;
    in.dt = app.frameDt;
    in.on = hands.on() && app.options.handHints && c && !app.bodyPalette.empty() && !app.bulletOn && !app.cine.on && !app.loading.active() &&
            !app.video.active() && !app.raceMenu.isOpen() && !app.combat.vatsActive() && app.state == XR_SESSION_STATE_FOCUSED;
    if (in.on) {
        in.menu = menuInFront(app), in.pip = pipboyCapturesInput(app.pip);
        in.armed = app.weaponShown, in.crouched = app.clicks.crouched;
        in.weapon = app.character && app.character->playerWeapon() != 0;
        in.support = app.hands.twoHanded();
        if (const f3::WeaponStats* s = in.armed && app.options.twoHands && in.weapon ? app.character->weaponStats(app.character->playerWeapon()) : nullptr) in.longGun = f3::weaponIsLong(s->anim);
        in.combat = c->isInCombat(f3::CharacterSystem::kPlayerRef) || c->isCombatTarget(f3::CharacterSystem::kPlayerRef);
        in.canFly = app.jetpack || app.options.rescueFlight;
        in.dry = in.armed && c->clip() == 0 && c->reserve() > 0;
        for (int h = 0; h < 2; ++h) in.valid[h] = hands.valid(h) && app.rawHand[h].valid;
        in.out = hands.out();
    }
    if (!app.options.handsKnown && app.handHints.logic.known) app.handHints.logic = {};  // en los ajustes se han pedido otra vez
    app.handHints.logic.known = app.options.handsKnown;
    if (app.handHints.update(in, app.gameData.get(), elbow, wrist, eye, app.compass.color, app.options.hudOpacity)) {
        app.options.handsKnown = app.handHints.logic.known;
        if (!app.options.save(optionsPath(app))) LOGE("ajustes: no se pueden guardar en %s", optionsPath(app).c_str());
    }
}

// ¿Se puede señalar la pantalla de radio del Vertibird? Desde los asientos de delante, con las manos o con los mandos
bool radioInReach(const App& app) {
    return app.radio.up && app.vertibird.craft.aboard && app.vertibird.ready() && app.vertibird.cabin() && app.state == XR_SESSION_STATE_FOCUSED;
}

// El mando o la mano derecha señala la pantalla: el rayo sale solo si cae en ella, para no estorbar volando
void pointRadio(App& app, const float eye[3], XrTime now) {
    auto& r = app.radio;
    const HandInput& hands = HandInput::get();
    f3::MenuPointer::Ray ray;
    if (hands.on()) {
        ray.valid = hands.ray(ray.from, ray.dir), ray.press = hands.out().press;
        ray.finger = ray.valid && hands.finger(ray.tip, ray.point);
    } else if (app.aimSpace != XR_NULL_HANDLE) {
        XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
        const XrSpaceLocationFlags need = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
        ray.valid = XR_SUCCEEDED(xrLocateSpace(app.aimSpace, app.space, now, &loc)) && (loc.locationFlags & need) == need;
        const XrQuaternionf& q = loc.pose.orientation;
        ray.from[0] = loc.pose.position.x, ray.from[1] = loc.pose.position.y, ray.from[2] = loc.pose.position.z;
        ray.dir[0] = -2 * (q.x * q.z + q.w * q.y), ray.dir[1] = -2 * (q.y * q.z - q.w * q.x), ray.dir[2] = -(1 - 2 * (q.x * q.x + q.y * q.y));
        ray.press = app.triggerDown;
    }
    float w[3][3], s[3][3];
    app.vertibird.craft.radioScreen(w[0], w[1], w[2]);
    const Mat4 m = worldToStage(app);
    for (int i = 0; i < 3; ++i)
        for (int k = 0; k < 3; ++k) s[i][k] = m.m[k] * w[i][0] + m.m[4 + k] * w[i][1] + m.m[8 + k] * w[i][2] + m.m[12 + k];
    float model[16];
    f3::radioPanel(s[0], s[1], s[2], model);
    f3::MenuPointer::Panel p;
    p.id = &r, p.model = model, p.hits = &r.hits;
    p.halfW = f3::kRadioWide / 2 / kUnitsPerMeter, p.halfH = f3::kRadioHigh / 2 / kUnitsPerMeter;
    const f3::MenuPointer::Out o = app.menuRay.pointer.update(std::min(app.frameDt, 0.1f), ray, p);
    r.pointed = o.on || o.down;
    r.hovered = o.hover, r.over = o.hit;
    if (o.scroll) r.desk.scroll(o.scroll);
    if (o.click && r.desk.press(o.hit)) haptic(app, 0.3f, 30);
    if (r.pointed) app.menuRay.show(o, p, ray.from, eye, app.compass.color);
    else app.menuRay.hide();
}

// Sin mandos, los menús se manejan con el láser que sale de la mano derecha: señalar elige, pellizcar acepta y arrastrar mueve
// la lista. De cerca, el índice toca la pantalla. Con todo ya colocado: lo que pulse cuenta para el fotograma siguiente
void updateMenuRay(App& app, const XrVector3f& headPos, XrTime now) {
    const HandInput& hands = HandInput::get();
    f3::MenuPointer::Panel p;
    enum { kNone, kTitle, kRace, kPip, kGame } where = kNone;
    if (hands.on() && !app.loading.active() && !app.video.active()) {
        if (app.title.active()) where = app.title.pointPanel(p) ? kTitle : kNone;
        else if (app.raceMenu.isOpen()) where = app.raceMenu.pointPanel(p) ? kRace : kNone;
        else if (pipboyCapturesInput(app.pip)) where = pipboyPointPanel(app.pip, p) ? kPip : kNone;
        else if (app.game.menuOpen()) where = app.game.pointPanel(p) ? kGame : kNone;
    }
    app.menuRayOn = where != kNone;
    if (where != kPip) app.pip.pointWait = 0;  // otra partida empieza su cuenta de cero
    if (!menuInFront(app) && radioInReach(app)) {
        const float eye[3] = {headPos.x, headPos.y, headPos.z};
        return pointRadio(app, eye, now);
    }
    app.radio.pointed = app.radio.hovered = false;
    f3::MenuPointer::Ray ray;
    ray.valid = where != kNone && hands.ray(ray.from, ray.dir);
    ray.finger = ray.valid && hands.finger(ray.tip, ray.point);
    ray.press = hands.on() && hands.out().press;
    const f3::MenuPointer::Out o = app.menuRay.pointer.update(std::min(app.frameDt, 0.1f), ray, p);
    const float eye[3] = {headPos.x, headPos.y, headPos.z};
    if (where == kNone) return app.menuRay.hide();
    app.menuRay.show(o, p, ray.from, eye, where == kPip && !app.pip.showFront ? f3::CompassView::kMain : app.compass.color);
    if (where == kTitle && !hands.calibrating()) app.title.point(o);  // midiendo la postura, las manos no eligen
    if (where == kRace) app.raceMenu.point(o);
    if (where == kPip) pipboyPoint(app.pip, o);
    if (where == kGame) app.game.point(o);
}

// Fuera, siempre; dentro, solo en el modo de Port Dev. Quien tiene la clave y el modo apagado, en ningún sitio
bool laserWorks(const App& app) {
    if (app.marks.dev() && !app.help.devOn()) return false;
    return app.exterior.active() || (app.help.devOn() && app.ready && app.loaded);
}

void notePointed(App& app);

// Puntero láser de depuración: se enciende y apaga manteniendo los dos sticks pulsados 3 s (readClicks) o en PORT DEV.
// El rayo del mando derecho señala objetos y el gatillo derecho escribe en el registro qué es cada uno (para localizar los
// fallos de las pruebas) y, con la clave, en un fichero con su foto; esa pulsación no hace nada más (updatePlayer). Va
// después de mover al jugador.
void updatePointer(App& app, XrTime now) {
    const bool mark = app.markPressed;
    app.markPressed = false;
    App::Laser& z = app.laser;
    z.on = false, z.where = App::Laser::kNothing;
    app.exterior.stopPointing();
    if (!app.pointerOn || !laserWorks(app) || app.aimSpace == XR_NULL_HANDLE) return;
    XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
    const XrSpaceLocationFlags need = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    bool ok = XR_SUCCEEDED(HandInput::get().locate(app.aimSpace, app.space, now, &loc)) && (loc.locationFlags & need) == need;
    float origin[3] = {0, 0, 0}, dir[3] = {0, 0, 1};
    if (ok) {
        stageToWorld(app, loc.pose.position, origin);
        // Adelante del mando (-Z en su espacio), girado por su orientación, y del espacio STAGE al del juego
        const XrQuaternionf& q = loc.pose.orientation;
        float sx = -2 * (q.x * q.z + q.w * q.y), sy = -2 * (q.y * q.z - q.w * q.x), sz = -(1 - 2 * (q.x * q.x + q.y * q.y));
        float ax = sx, ay = -sz, az = sy;
        float c = std::cos(app.playerYaw), sn = std::sin(app.playerYaw);
        dir[0] = c * ax - sn * ay;
        dir[1] = sn * ax + c * ay;
        dir[2] = az;
        float l = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
        if (l > 0) for (float& v : dir) v /= l;
    }
    if (!ok) return;
    z.on = true;
    std::memcpy(z.from, origin, sizeof z.from), std::memcpy(z.dir, dir, sizeof z.dir);
    z.pick = {};
    z.pick.dist = f3x::ExteriorView::kPointerRange;
    if (app.exterior.active() && app.exterior.point(origin, dir, z.pick.dist, z.pick)) z.where = App::Laser::kOutside;
    const auto look = [&](const f3::CellScene& scene, const std::vector<std::vector<std::vector<float>>>& palettes, const f3::DoorAnimator& doors, const f3::SceneFx& fx) {
        return f3::pickScene(scene, origin, dir, [&](int pi) {
            f3::PickPose p;
            if (size_t(pi) < palettes.size()) p.bones = &palettes[size_t(pi)];
            p.pieces = doors.shapeDeltas(pi), p.fx = fx.shapes(pi);
            return p;
        }, z.pick);
    };
    if (!app.exterior.active() && look(app.loaded->scene, app.palettes, app.doorAnim, app.fx)) z.where = App::Laser::kRoom;
    for (const auto& b : app.extras.batches())
        if (look(b->scene, b->palettes, b->anim, b->fx)) z.where = App::Laser::kExtra, z.batch = b.get(), app.exterior.stopPointing();
    if (mark) notePointed(app);
}

// La tanda a la que apunta el láser, si sigue ahí
ExtraRefs::Batch* laserBatch(App& app) {
    for (const auto& b : app.extras.batches())
        if (b.get() == app.laser.batch) return b.get();
    return nullptr;
}

// Al registro y, con la clave de Port Dev, al fichero de marcas
const char* modeName(const App& app) {
    static const char* const kModes[] = {"Custom", "Performance", "Performance 2", "Quality"};
    return app.activeRenderMode >= 0 && app.activeRenderMode < 4 ? kModes[app.activeRenderMode] : "?";
}

void notePointed(App& app) {
    const App::Laser& z = app.laser;
    f3::BugMark m;
    std::memcpy(m.player, app.feetWorld, sizeof m.player), std::memcpy(m.origin, z.from, sizeof m.origin), std::memcpy(m.dir, z.dir, sizeof m.dir);
    m.dist = z.pick.dist;
    for (int i = 0; i < 3; ++i) m.point[i] = z.from[i] + z.dir[i] * z.pick.dist;
    const f3::CellScene* scene = nullptr;
    if (z.where == App::Laser::kOutside) scene = app.exterior.pointed(m.terrain);
    else if (z.where == App::Laser::kRoom) scene = &app.loaded->scene;
    else if (z.where == App::Laser::kExtra)
        if (const auto* b = laserBatch(app)) scene = &b->scene;
    if (scene) f3::describe(*scene, app.esm.get(), z.pick, m);
    if (app.exterior.active()) {
        char at[64];
        std::snprintf(at, sizeof at, "world %08X cell %d,%d", unsigned(app.exterior.worldId()), f3::cellCoord(app.player[0]), f3::cellCoord(app.player[1]));
        m.place = at;
    } else m.place = app.loaded->scene.cellEditorId;
    LOGI("MARCA %u: %s", ++app.marked, f3::markText(m).c_str());
    if (!app.marks.dev()) {
        haptic(app, m.hit ? 0.6f : 0.2f, 60);
        if (!m.hit) app.exterior.skipHours(3);  // apuntando al cielo, para ver la luz a otras horas
        return;
    }
    m.version = std::string(F3_VERSION) + " " + F3_COMMIT;
    m.mode = modeName(app);
    if (f3::GameWorld* w = app.game.world()) m.clock = w->clock();
    const int number = app.marks.add(m);
    haptic(app, number ? 0.6f : 0.2f, number ? 60 : 250);
    if (number) app.markPhotos.push_back(number), app.help.askThere(number, m.ref);
    app.game.notify(number ? "Mark " + std::to_string(number) + " saved. " + app.marks.lastText() : "The mark could not be saved.");
    if (!number) LOGE("marcas: no se puede escribir en %s", app.marks.folder().c_str());
}

// Lo que quita el modo de Port Dev al apagarse
void devModeChanged(App& app, bool on) {
    LOGI("Port Dev: modo %s", on ? "encendido" : "apagado");
    app.pointerOn = app.jetpack = false;
    app.snow.mode = f3::NewYear::Auto;
    app.exterior.skipHours(-app.exterior.skipped());
}

// La página PORT DEV de la pausa, si está la clave
void initMarks(App& app) {
    const char *own = app.android->activity->internalDataPath, *shared = app.android->activity->externalDataPath;
    if (!app.marks.unlock(own ? own : "", shared ? shared : "")) return;
    LOGI("Port Dev: con clave");
    auto& dev = app.character->saves.dev;
    dev.laser = [&app] { return app.pointerOn; };
    dev.toggleLaser = [&app] { app.pointerOn = !app.pointerOn; };
    dev.kind = [&app] { return app.marks.kind(); };
    dev.nextKind = [&app] { app.marks.nextKind(); };
    dev.count = [&app] { return app.marks.count(); };
    dev.last = [&app] { return app.marks.count() ? "Mark " + std::to_string(app.marks.last()) + ". " + app.marks.lastText() : std::string(); };
    dev.undo = [&app] { app.marks.undo(); };
    dev.snow = [&app] { return std::string(app.snow.label()); };
    dev.cycleSnow = [&app] { app.snow.cycle(); };
    dev.jetpack = [&app] { return app.jetpack; };
    dev.toggleJetpack = [&app] { app.jetpack = !app.jetpack; };
    dev.outside = [&app] { return app.exterior.active(); };
    dev.farTest = [&app] { return app.farTest.label(); };
    dev.startFarTest = [&app] { app.farTest.start(), LOGI("prueba de las sombras lejanas: empieza"); };
    dev.skipHours = [&app] { app.exterior.skipHours(3); };
    dev.skipped = [&app] { return int(std::lround(app.exterior.skipped())) % 24; };
}

// Nadar (f3::swimStep): con agua bastante honda bajo el jugador, en vez de andar. Devuelve true si nada.
bool swimMove(App& app, float body[3], float dx, float dy, float dt) {
    const bool outside = app.exterior.active();
    float wz = -1e30f;
    uint32_t type = 0;
    // Fuera, el agua de la celda cuenta por honda que sea: el río de Rivet City baja 1200 unidades, y con un límite de 400 quien
    // caía de la pasarela dejaba de nadar y se quedaba andando por el fondo. Dentro, el límite vale hasta que se nada
    bool water = outside ? app.exterior.waterAt(body[0], body[1], body[2] + 400, wz, &type, true)
                         : app.loaded->collision.waterAt(body[0], body[1], body[2] + 400, wz, app.swim.swimming);
    if (water && !outside) type = app.loaded->collision.waterType();
    app.waterType = water ? type : 0;
    if (!water) {
        app.swim.swimming = app.swim.wading = app.swim.underwater = false;
        return false;
    }
    float vel[3] = {dx / dt, dy / dt, 0};
    if (app.swim.swimming) {
        // Bajo el agua se va hacia donde se mira, también hacia arriba o abajo; algo más despacio que andando
        const float sp = std::hypot(vel[0], vel[1]), c = std::cos(app.headPitch);
        if (std::fabs(app.headPitch) > 0.25f) vel[0] *= c, vel[1] *= c, vel[2] = sp * std::sin(app.headPitch);
        for (float& v : vel) v *= 0.75f;
    }
    f3::WalkFn walk = [&app, outside](float* p, float x, float y, float& vz, float t) {
        return outside ? app.exterior.move(p, x, y, vz, t) : app.loaded->collision.move(p, x, y, vz, t);
    };
    f3::GroundFn ground = [&app, outside](float x, float y, float top, float bottom, float& z) {
        return outside ? app.exterior.groundHeight(x, y, top, bottom, z)
                       : app.loaded->collision.groundHeight(x, y, top, bottom, z);
    };
    return f3::swimStep(app.swim, body, vel, wz, app.velZ, dt, walk, ground);
}

// La mochila de Port Dev (f3::flyStep). Devuelve true si vuela, y entonces ya se ha movido
bool flyMove(App& app, float body[3], float dx, float dy, float dt) {
    if (!app.jetpack && !app.options.rescueFlight) return app.fly = {}, app.handFlight = {}, false;
    if (dt <= 0) return app.fly.flying;
    const bool hands = HandInput::get().on();
    const float fast = !app.fly.flying ? 1.0f : hands ? 1.2f : 2.0f;  // para cruzar la zona, el doble de deprisa; con las manos se perdía el control
    float vel[3] = {fast * dx / dt, fast * dy / dt, 0};
    if (app.fly.flying && std::fabs(app.headPitch) > 0.25f) {
        const float speed = std::hypot(vel[0], vel[1]), c = std::cos(app.headPitch);
        vel[0] *= c, vel[1] *= c, vel[2] = speed * std::sin(app.headPitch);
    }
    const bool outside = app.exterior.active(), free = !menuInFront(app) && !app.game.movementLocked();
    if (!hands || !free) app.handFlight = {};
    if (free && hands && HandInput::get().out().takeOff && !app.fly.flying) app.handFlight.rise(body[2]);
    if (free && hands && HandInput::get().out().land) app.handFlight.sink();
    const float lift = free && hands ? app.handFlight.update(body[2], 0.6f * HandInput::get().out().lift, dt) : 0;
    // Con las manos no hay botón de subir: saltar es saltar
    if (!f3::flyStep(app.fly, body, vel, free && !hands && app.jumpHeld, free && app.descending, dt, [&app, outside](float* p, float x, float y, float& vz, float t) {
            return outside ? app.exterior.move(p, x, y, vz, t) : app.loaded->collision.move(p, x, y, vz, t);
        }, lift)) return false;
    if (!app.fly.flying) app.handFlight = {};
    app.velZ = 0;
    app.swim.swimming = app.swim.wading = app.swim.underwater = false;
    app.onGround = !app.fly.flying;
    return true;
}

// Lo que el agua le hace al jugador (sin aire se ahoga; el agua irradiada da rads) y lo que el juego sabe de
// él (IsSwimming, IsInDangerousWater, IsRaining, IsMoving). Aire: 20 s y 10 de salud por segundo sin él; ni uno
// ni otro está en Fallout3.esm (van en el programa), son a ojo. Rads: los de beber esa agua por
// fSwimRadiationDamageMult (0,1) por segundo: en el Potomac, 1 rad/s.
void waterEffects(App& app, float dt) {
    constexpr float kMaxBreath = 20, kDrownDamage = 10;
    constexpr uint32_t kPlayer = 0x14;
    if (app.swim.underwater) app.swim.breath += dt;
    else app.swim.breath = std::max(0.0f, app.swim.breath - 4 * dt);
    const f3::WaterKind* wk = app.waterType && app.esm ? &f3::waterKind(*app.esm, app.waterType) : nullptr;
    f3::GameWorld* w = app.game.active() ? app.game.world() : nullptr;
    if (!w) return;
    f3::GameWorld::PlayerEnv env;
    env.swimming = app.swim.swimming;
    env.underwater = app.swim.underwater;
    env.inWater = app.swim.wading;
    env.dangerousWater = wk && wk->dangerous();
    env.raining = app.exterior.active() && (app.exterior.sky().state().classification & 0x04) != 0;
    env.speed = std::hypot(app.moveVel[0], app.moveVel[1]);
    env.running = app.gait.running();
    w->setPlayerEnv(env);
    f3::ActorHooks& A = w->actorHooks();
    if (wk && app.swim.wading && wk->drinkRads > 0)
        A.radiate(kPlayer, wk->drinkRads * A.gameSetting("fSwimRadiationDamageMult", 0.1) * dt);
    if (app.swim.breath > kMaxBreath && A.getAV(kPlayer, f3::av::WaterBreathing) <= 0)
        A.damageAV(kPlayer, f3::av::Health, kDrownDamage * dt);
    bool fadeOut;
    float fadeSeconds;
    if (w->takeSfxFade(fadeOut, fadeSeconds)) f3a::fadeEffects(fadeOut, fadeSeconds);
    float radioPos[3];
    f3a::radioSpeaker(w->radioSpeaker(radioPos) ? radioPos : nullptr);
}

// Beber del agua: activar mirando hacia abajo con el agua al alcance (a los pies o justo delante) y nada más a
// lo que apuntar. Se lanza el hechizo de beber de ese agua (XNAM del WATR: en el Yermo, cura y da radiación).
bool tryDrink(App& app, float yaw) {
    if (app.headPitch > -0.35f || !app.esm || app.swim.underwater) return false;
    f3::GameWorld* w = app.game.active() ? app.game.world() : nullptr;
    if (!w) return false;
    const float* p = app.feetWorld;
    for (float ahead : {0.0f, 60.0f, 110.0f}) {
        const float x = p[0] - std::sin(yaw) * ahead, y = p[1] + std::cos(yaw) * ahead;
        float z = 0;
        uint32_t type = 0;
        bool found = false;
        if (app.exterior.active()) found = app.exterior.waterAt(x, y, p[2] + 60, z, &type);
        else if (app.ready && app.loaded && app.loaded->collision.waterAt(x, y, p[2] + 60, z))
            found = true, type = app.loaded->collision.waterType();
        if (!found || z < p[2] - 90) continue;  // demasiado abajo para llegar
        const f3::WaterKind& wk = f3::waterKind(*app.esm, type);
        if (!wk.drinkSpell) return false;
        w->actorHooks().castOnSelf(0x14, wk.drinkSpell);
        LOGI("bebe agua (%08x): hechizo %08x, %.0f rad, %.0f de salud", type, wk.drinkSpell, wk.drinkRads, wk.drinkHealth);
        return true;
    }
    return false;
}

// Pasos (por el material de lo que se pisa) y el sonido apagado con la cabeza bajo el agua
void playerSounds(App& app, float dt) {
    f3::Surface surf = f3::Surface::ConcSolid;
    const float* p = app.feetWorld;
    if (app.swim.wading) surf = f3::Surface::Water;
    else if (app.exterior.active()) surf = app.exterior.groundSurface(p[0], p[1], p[2]);
    else if (app.ready && app.loaded) app.loaded->collision.groundSurface(p[0], p[1], p[2] + 8, p[2] - 16, surf);
    f3a::footsteps(p, dt, std::hypot(app.moveVel[0], app.moveVel[1]), app.onGround, app.clicks.crouched, app.gait.running(),
                   app.gait.runBlend(), f3::surfaceFolder(surf));
    f3a::underwater(app.swim.underwater);
    // Los de los personajes que andan cerca (hasta ~20 m; más lejos no se oirían)
    f3::GameWorld* w = app.game.active() ? app.game.world() : nullptr;
    if (!w) return;
    static std::vector<f3::GameWorld::Mover> movers;
    w->movers(movers);
    for (const auto& m : movers) {
        if (m.id == 0x14) continue;
        const float dx = m.pos[0] - p[0], dy = m.pos[1] - p[1];
        if (dx * dx + dy * dy > 1400.0f * 1400.0f) continue;
        f3::Surface s = f3::Surface::ConcSolid;
        if (app.exterior.active()) s = app.exterior.groundSurface(m.pos[0], m.pos[1], m.pos[2]);
        else if (app.ready && app.loaded)
            app.loaded->collision.groundSurface(m.pos[0], m.pos[1], m.pos[2] + 8, m.pos[2] - 16, s);
        f3a::npcFootsteps(m.id, m.pos, dt, m.speed, f3::surfaceFolder(s));
    }
}

// Botón de saltar (B). Se lee en todos los fotogramas, también con un menú delante: B además vuelve y cierra, y la
// pulsación que ha cerrado un menú no debe saltar cuando se quede el juego delante. Llamar justo tras xrSyncActions.
void readJump(App& app) {
    XrActionStateGetInfo gi{XR_TYPE_ACTION_STATE_GET_INFO};
    gi.action = app.jumpAction;
    XrActionStateBoolean st{XR_TYPE_ACTION_STATE_BOOLEAN};
    HandInput::get().boolean(app.session, &gi, &st);
    const bool down = st.isActive && st.currentState;
    const bool busy = menuInFront(app) || app.game.movementLocked(), fresh = down && !app.jumpHeld && !busy;
    app.jumpPressed = fresh && !app.sittingDown;
    app.standPressed = fresh && app.sittingDown;  // sentado, B levanta
    app.jumpHeld = down;
}

// ¿B sube en vez de saltar? Con las manos se salta aunque el vuelo esté encendido
bool jumpFlies(const App& app) { return (app.jetpack || app.options.rescueFlight) && (!HandInput::get().on() || app.fly.flying); }

// Settings > Hands > Neutral Pose: la mide HandInput y se guarda con los ajustes. Salir del menú o restablecerlos la deja como estaba
void updateHandRest(App& app) {
    HandInput& hands = HandInput::get();
    int& step = app.options.restStep;
    if (!app.title.active()) step = 0;
    if (step == f3::HandCalibration::kReady && !hands.calibrating()) hands.calibrate();
    else if (step == 0 && hands.calibrationStep()) hands.cancelCalibration();
    if (hands.takeRest(app.options.rest) && !app.options.save(optionsPath(app))) LOGE("ajustes: no se pueden guardar en %s", optionsPath(app).c_str());
    if (step != hands.calibrationStep()) step = hands.calibrationStep(), app.title.redrawOptions();
}

// La altura que se enseña tras andar (world/step_ease.h). from: dónde estaba; to: dónde lo ha dejado move; z: la definitiva, con
// los choques de después (cosas sueltas, el Vertibird), que no son escalones
float easedFeet(App& app, const float from[3], const float to[3], float z, bool onFoot, float dt) {
    const float dx = to[0] - from[0], dy = to[1] - from[1], moved = std::hypot(dx, dy);
    float slope = 0, back;
    if (onFoot && moved > 0.01f) {
        const float x = to[0] - dx / moved, y = to[1] - dy / moved, top = to[2] + 2, bottom = to[2] - 64;
        const bool found = app.exterior.active() ? app.exterior.groundHeight(x, y, top, bottom, back) : app.loaded->collision.groundHeight(x, y, top, bottom, back);
        if (found && std::fabs(to[2] - back) < 1) slope = to[2] - back;
    }
    return app.stepEase.update(z - (to[2] - from[2]), z, onFoot, slope, moved, dt);
}

// Salto: solo desde el suelo y una vez por pulsación
void jump(App& app) {
    if (!app.jumpPressed || !app.onGround) return;
    app.velZ = f3::CollisionWorld::jumpVelocity();
    app.onGround = false;
}

// ¿Lleva más peso del que puede? Entonces no corre
bool overEncumbered(App& app) {
    f3::GameWorld* w = app.game.active() && app.systemsUp ? app.game.world() : nullptr;
    if (!w) return false;
    f3::ActorHooks& A = w->actorHooks();
    return A.getAV(0x14, f3::av::InventoryWeight) > A.getAV(0x14, f3::av::CarryWeight);
}

// Clics de los sticks: agacharse (izquierdo), correr o andar (derecho) y los dos 3 s, el puntero de depuración
void readClicks(App& app, float dt) {
    const auto down = [&app](XrAction action) {
        XrActionStateGetInfo gi{XR_TYPE_ACTION_STATE_GET_INFO};
        gi.action = action;
        XrActionStateBoolean st{XR_TYPE_ACTION_STATE_BOOLEAN};
        return XR_SUCCEEDED(HandInput::get().boolean(app.session, &gi, &st)) && st.isActive && st.currentState;
    };
    const bool menu = menuInFront(app);
    const bool crouchWas = app.clicks.crouched;
    const f3::StickClicks::Events e = app.clicks.update(down(app.crouchAction), down(app.runAction),
                                                        !menu && !app.game.movementLocked() && !app.toddler,
                                                        !menu && app.exterior.active(), dt);
    if (app.clicks.crouched != crouchWas) app.squat = app.clicks.crouched ? 1.0f : 0.0f;
    if (e.run) {
        haptic(app, 0.4f, 50);
        LOGI("correr: %s", app.clicks.run ? "sí" : "no");
        app.options.running = app.clicks.run;
        if (!app.options.save(optionsPath(app))) LOGE("ajustes: no se pueden guardar en %s", optionsPath(app).c_str());
        if (app.clicks.run && (app.tooHeavy = overEncumbered(app))) {
            app.game.notify("You are overencumbered and cannot run!");
            app.heavySaid = true;
        }
    }
    if (e.laser && (!app.marks.dev() || app.help.devOn())) {
        app.pointerOn = !app.pointerOn;
        if (!app.pointerOn && !app.marks.dev()) app.exterior.skipHours(-app.exterior.skipped());  // con la clave, se quita en PORT DEV
        haptic(app, 0.5f, 150);
        LOGI("puntero de depuración %s", app.pointerOn ? "encendido" : "apagado");
    }
}

// Velocidad (unidades/s) con el stick empujado eso (0-1): andar, correr, agachado, cojo o cargado
float moveSpeed(App& app, float stick, float dt) {
    f3::PlayerMoveInput in;
    in.stick = stick;
    in.dt = dt;
    in.toddler = app.toddler;
    in.swimming = app.swim.swimming;
    in.run = app.clicks.run || HandInput::get().running();
    in.sneaking = app.clicks.crouched || app.bodyState.crouch > 0.5f;
    if (f3::GameWorld* w = app.game.active() && app.systemsUp ? app.game.world() : nullptr) {
        constexpr uint32_t kPlayer = 0x14;
        f3::ActorHooks& A = w->actorHooks();
        if (!app.gaitSettings) {
            app.gait.settings.read([&A](const std::string& n, double f) { return A.gameSetting(n, f); });
            app.gaitSettings = true;
            const f3::PlayerMoveSettings& s = app.gait.settings;
            LOGI("andar: %.0f u/s, corriendo x%.2f, agachado x%.2f, una pierna x%.2f, las dos x%.2f; %.0f de peso frenan x%.2f "
                 "con el arma, x%.2f sin ella, que va a x%.2f", s.base, s.runMult, s.sneakMult, s.oneLeg, s.twoLegs, s.weightMax,
                 s.drawnDrag, s.stowedDrag, s.stowedMult);
        }
        in.speedMult = float(A.getAV(kPlayer, f3::av::SpeedMult));
        in.crippledLegs = (A.getAV(kPlayer, f3::av::LeftMobilityCondition) <= 0) + (A.getAV(kPlayer, f3::av::RightMobilityCondition) <= 0);
        if ((app.weightCheck -= dt) <= 0) {  // pesar el inventario entero, dos veces por segundo
            app.weightCheck = 0.5f;
            app.tooHeavy = overEncumbered(app);
        }
        in.overEncumbered = app.tooHeavy;
        if (A.getAV(kPlayer, f3::av::IgnoreCrippledLimbs) > 0) in.crippledLegs = 0;
        // El arma equipada va siempre en la mano: "guardada" es no llevar ninguna
        if (app.character) in.load = {app.character->playerEquippedWeight(), app.equippedWeapon != 0};
    }
    const float v = app.gait.update(in);
    if (app.gait.blockedByWeight() && !app.heavySaid) app.game.notify("You are overencumbered and cannot run!");
    app.heavySaid = app.gait.blockedByWeight() || (app.heavySaid && app.tooHeavy);
    return v;
}

// Enseña lo que se mira de cerca: lo que se activa y, si no hay, lo que se puede coger con la mano
void setAimed(App& app, uint32_t use, const float eye[3], float yaw, const std::string& own = {}) {
    const uint32_t was = app.aimedGrab;
    app.aimedGrab = app.game.active() && !app.loose.held()
                        ? app.game.aimedGrab(eye, yaw, [&app](uint32_t id) { return app.loose.grabbable(id); }) : 0;
    if (!own.empty()) return app.game.setAim(0, false, own);
    if (!use && app.aimedGrab && app.aimedGrab != was) haptic(app, 0.25f, 30);
    app.game.setAim(use ? use : app.aimedGrab, !use);
}

// Lo que usa A: lo de la partida que se tiene delante. eye: a la altura de los pies
uint32_t aimedUsable(App& app, const float eye[3], float headYaw, const XrVector3f& headPos) {
    float eyes[3];
    stageToWorld(app, headPos, eyes);
    const float yaw = app.playerYaw + headYaw, across = std::cos(app.headPitch);
    const float dir[3] = {-std::sin(yaw) * across, std::cos(yaw) * across, std::sin(app.headPitch)};
    return app.game.aimedUsable(eye, yaw, eyes, dir);
}

// Sin nada al alcance de lo de siempre: lo grande que se tiene delante, por su cuerpo (la bomba de Megatón)
uint32_t usableAhead(App& app, float headYaw, const XrVector3f& headPos) {
    float eye[3];
    stageToWorld(app, headPos, eye);
    const float yaw = app.playerYaw + headYaw, across = std::cos(app.headPitch);
    const float dir[3] = {-std::sin(yaw) * across, std::cos(yaw) * across, std::sin(app.headPitch)};
    return app.game.usableAhead(eye, dir);
}

// La figura de origami que se tiene delante, si no hay nada de la partida o se la está mirando a ella
const f3::OrigamiSpot* origamiAhead(App& app, float headYaw, const XrVector3f& headPos, bool other) {
    if (!app.game.active() || !app.game.world() || (!app.game.world()->activationEnabled() && !app.game.world()->visiting())) return nullptr;
    float eye[3];
    stageToWorld(app, headPos, eye);
    const float yaw = app.playerYaw + headYaw, across = std::cos(app.headPitch);
    const float dir[3] = {-std::sin(yaw) * across, std::cos(yaw) * across, std::sin(app.headPitch)};
    bool direct = false;
    const f3::OrigamiSpot* s = f3::aimedOrigami(app.loaded->scene.cellEditorId, eye, app.player[2], dir, &direct, &app.loaded->collision);
    return s && (direct || !other) && f3::origamiNote(s->figure) ? s : nullptr;
}

// El gatillo derecho hace de A solo cuando no es para pelear. Con un arma en la mano, disparar junto a un muerto o una caja
// los registraba y paraba la partida: ahí usa solo A. Queda hablar con quien se tiene delante, si no hay pelea: el que
// usa el gatillo para eso no debe pegarle un tiro. Se decide al apretarlo y vale hasta soltarlo
bool triggerIsForUse(App& app) {
    f3::GameWorld* w = app.game.world();
    if (!w || !w->fightingEnabled()) return true;
    f3::CombatWorld& c = *app.combat.combat();
    for (const f3::Combatant& a : c.combatants())
        if (!a.off && a.state != f3::Combatant::kDead && c.isInCombat(a.ref) && c.combatTarget(a.ref) == f3::kHookPlayerRef) return false;
    const f3::Combatant* who = app.aimedUsable ? c.combatant(app.aimedUsable) : nullptr;
    const bool alive = who && who->state != f3::Combatant::kDead;
    if (!app.character || !app.character->playerWeapon()) return !alive;  // a manos vacías puede ser un puñetazo: talkWithTap
    return alive;
}

// A manos vacías y con alguien delante, apretar el gatillo puede ser hablarle o pegarle: hablar es un toque con la mano
// quieta, y se sabe al soltarlo. Antes hablaba siempre, y no había forma de empezar a pegar a los Tunnel Snakes con la derecha
bool talkWithTap(App& app, bool trigger, bool edge) {
    constexpr float kTap = 0.4f, kStill = 12;
    float hand[3];
    for (int k = 0; k < 3; ++k) hand[k] = app.rawHand[1].pos[k] - app.player[k];
    if (edge) {
        const f3::GameWorld* w = app.game.world();
        const f3::Combatant* who = w && app.aimedUsable ? app.combat.combat()->combatant(app.aimedUsable) : nullptr;
        const bool bare = !app.triggerUses && app.character && !app.character->playerWeapon();
        app.talkTap = bare && who && who->state != f3::Combatant::kDead && !app.combat.combat()->isInCombat(who->ref) ? 0.0f : -1.0f;
        std::memcpy(app.talkHand, hand, sizeof hand);
    }
    if (app.talkTap < 0) return false;
    if (trigger) {
        app.talkTap += app.frameDt;
        const float d[3] = {hand[0] - app.talkHand[0], hand[1] - app.talkHand[1], hand[2] - app.talkHand[2]};
        if (app.talkTap > kTap || d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > kStill * kStill) app.talkTap = -1;
        return false;
    }
    app.talkTap = -1;
    return true;
}

// ---------------------------------------------------------------- el Vertibird (world/vertibird.h)
// En el borde del mapa: lo que dice el juego, sin repetirlo a cada paso
void atBorder(App& app) {
    if (app.animTime < app.borderSaid && app.animTime > app.borderSaid - 8) return;
    app.borderSaid = app.animTime + 8;
    haptic(app, 0.3f, 60);
    app.game.notify(f3::borderMessage(*app.esm));
    LOGI("borde del mapa: en (%.0f %.0f)", app.player[0], app.player[1]);
}

f3::VertibirdWorld vertibirdWorld(App& app) {
    f3::VertibirdWorld w;
    w.ground = [&app](float x, float y, float top, float bottom, float& z) { return app.exterior.groundHeight(x, y, top, bottom, z); };
    w.water = [&app](float x, float y, float top, float& z) { return app.exterior.waterAt(x, y, top, z); };
    w.ray = [&app](const float* from, const float* dir, float far) { return app.exterior.raycast(from, dir, far); };
    w.ready = [&app](float x, float y) {
        const float at[3] = {x, y, 0};
        return app.exterior.ready(at);
    };
    if (const f3::Worldspace* ws = app.exterior.world()) {
        w.gap = [ws](float x, float y, float* in) { return ws->airBorder().gap(x, y, in); };
        w.walked = [ws](float x, float y) { return ws->landing(x, y); };
    }
    return w;
}

void leaveSeat(App& app) {
    app.vertibird.craft.aboard = app.vertibird.anchored = false;
    app.seatKf.clear();
    if (app.game.world()) app.game.world()->aboard = false;
    if (app.systemsUp) app.combat.combat()->playerSheltered = false;
}

// El Vertibird, donde lo tenga ese amigo: de invitado, el anfitrión (0), y de anfitrión, el invitado al que le ha dado los mandos.
// false: no lo hay. move: false, solo mirar si sigue ahí
bool followFriend(App& app, int who, float dt, bool move = true) {
    VertibirdView& v = app.vertibird;
    f3net::Pose p;
    if (!app.help.friendPlace(who, p)) return v.craft.here;  // aún no se sabe
    if (!p.ride.on || !app.exterior.active() || p.place != app.exterior.worldId()) return false;
    if (!move) return true;
    if (!visiting(app) && p.ride.seat != f3net::Ride::kPilot) return false;  // aún no ha cogido los mandos
    const bool was = v.craft.flying, known = v.craft.here;
    v.world = p.place;
    v.craft.follow(p.ride.pos, p.ride.yaw, p.ride.flying, p.ride.power, p.ride.tilt, dt, who);
    if (known && was != p.ride.flying)
        if (const f3::Record* s = app.esm->byEditorId(was ? "OBJVertibirdLand" : "OBJVertibirdTakeoff")) f3a::sound(s->formId, v.craft.pos);
    return true;
}

bool followHost(App& app, float dt) { return followFriend(app, 0, dt); }

// El menú de a bordo: los asientos, los mandos y el armario (world/cabin_crew.h). Lo elegido se hace con él ya cerrado
void openCabin(App& app) {
    f3::GameWorld* w = app.game.active() ? app.game.world() : nullptr;
    VertibirdView& v = app.vertibird;
    if (!w || !v.craft.aboard || menuInFront(app)) return;
    const std::string names[App::kFriends] = {app.help.friendName(0), app.help.friendName(1), app.help.friendName(2)};
    const std::vector<f3::CabinChoice> all = app.help.crew().choices(names, !v.craft.flying);
    std::vector<std::string> labels;
    for (const f3::CabinChoice& c : all) labels.push_back(c.label);
    if (labels.empty()) return;
    w->ask(app.help.crew().list(names), labels, [&app, all](int i) {
        if (i < 0 || size_t(i) >= all.size() || !app.vertibird.craft.aboard) return;
        const f3::CabinChoice& c = all[size_t(i)];
        if (c.what == f3::CabinChoice::kLocker) app.vertibird.locker = true;
        else if (c.what == f3::CabinChoice::kOut) app.vertibird.getOut = true;
        else if (c.what == f3::CabinChoice::kSeat) app.help.crew().want(c.seat);
    }, "Vertibird");
}

// En cada fotograma: quién va en cada asiento, y el propio si lo han cambiado
void updateCrew(App& app) {
    VertibirdView& v = app.vertibird;
    app.help.updateCabin(steadySeconds(), v.craft.aboard);
    if (!v.craft.aboard) { v.locker = v.getOut = false; return; }
    if (!app.radio.desk.more) app.radio.desk.more = [&app] { openCabin(app); };
    if (v.locker && !menuInFront(app)) {
        v.locker = false;
        if (app.game.world()) app.game.world()->openLocker();
    }
    const int seat = app.help.crew().mine();
    if (seat < 0 || seat == v.seat) return;
    if (!seat) app.game.notify(HandInput::get().on() ? "You have the controls. Left fist flies, right palm turns and climbs." : "You have the controls. Left stick flies. Right stick turns, climbs and descends.");
    else if (!v.seat && app.help.crew().pilot() > f3::CabinCrew::kMe) app.game.notify(app.help.friendName(app.help.crew().pilot() - f3::CabinCrew::kFriend) + " has the controls.");
    v.seat = seat, v.anchored = false;
    haptic(app, 0.5f, 60);
    LOGI("vertibird: al asiento %d", seat);
}

// Al entrar en la partida de otro, o al volver, la emisora de la de antes no cuenta: manda la que suene allí
void radioPlace(App& app) {
    if (const bool visit = visiting(app); visit != app.radio.visit) app.radio.visit = visit, app.radio.desk.forget();
}

// La radio de internet. La del Vertibird suena mientras se va a bordo, y la misma para todos (poseFriend y updateBody dicen la de
// cada uno); la del Pip-Boy, donde sea y solo para el jugador
void updateRadio(App& app, float dt) {
    auto& r = app.radio;
    const VertibirdView& v = app.vertibird;
    radioPlace(app);
    const bool aboard = v.craft.aboard && v.cabin();
    f3::CabinRadio& pip = r.line.pip;
    f3::GameWorld* w = app.game.active() ? app.game.world() : nullptr;
    if (app.character) app.character->worldRadio = &pip;
    const bool open = app.character && app.character->menus().airOpen();
    if ((aboard || open) && !r.up) {
        if (!r.air.init(app.env, app.android->activity->clazz)) return;
        r.line.look = [&r](const std::string& code) { r.air.look(code); };
        r.line.play = [&r](const std::string& id) {
            LOGI("radio de internet: %s", id.empty() ? "apagada" : id.c_str());
            id.empty() ? r.air.stop() : r.air.play(id);
        };
        r.up = true;
    }
    if (!r.up) return;
    if (w && w->station()) pip.off();  // se ha puesto una del juego
    r.desk.aboard(aboard), pip.aboard(open || pip.tuned().on());
    r.line.update(dt);
    if (w) w->outsideRadio = r.line.on();
    if (pip.changed() && app.character) app.character->menus().airChanged();
    if (!aboard && !open && !r.line.on()) return;
    if ((r.ask -= dt) <= 0) {  // cada pregunta cruza a Java: no hace falta en todos los fotogramas
        r.ask = 0.2f;
        if (const std::string list = r.air.list(); !list.empty()) r.line.give(list);
        const int state = r.air.state();
        if (state != r.heard) LOGI("radio de internet: %s", state == 1 ? "buscando" : state == 2 ? "sonando" : state == 3 ? "no suena" : "callada");
        r.heard = state;
        r.line.hear(state, r.air.name());
        const float loud = std::min(1.0f, r.line.sounding().volume() * app.options.volumeGain(f3::GameOptions::kRadio) * app.options.volumeGain(f3::GameOptions::kMaster));
        r.air.volume(loud, loud);
    }
    if (aboard && v.ready() && (r.desk.draw(r.canvas, r.hits, r.hovered ? &r.over : nullptr) || !r.painted)) app.vertibird.paint(r.canvas), r.painted = true;
}

// La luz de un Vertibird, según el sol que le dé a él: en el morro, en medio y en la cola
const f3::CellScene& craftLight(App& app, const f3::Vertibird& c) {
    constexpr float kLook[3][3] = {{0, 420, 260}, {0, 0, 320}, {0, -420, 320}};
    float at[3][3];
    for (int i = 0; i < 3; ++i) c.toWorld(kLook[i], at[i]);
    const uint32_t key = &c == &app.vertibird.craft ? 100 : 0x80000000u | (uint32_t(int(c.pos[0]) >> 6) * 73856093u ^ uint32_t(int(c.pos[1]) >> 6) * 19349663u);  // los parados, por su sitio
    return app.exterior.lighting(key, at, 3);
}

void boardVertibird(App& app) {
    VertibirdView& v = app.vertibird;
    v.seat = visiting(app) ? 1 : 0;
    v.craft.aboard = true, v.anchored = v.useFree = v.locker = v.getOut = false;
    v.pressed = v.xPressed = true;
    app.fly = {}, app.handFlight = {}, app.velZ = 0;
    app.clicks.crouched = false, app.squat = 0;
    app.seatKf = f3::vertibirdSeatPose();
    if (app.game.world()) app.game.world()->aboard = true;
    if (app.systemsUp) app.combat.combat()->playerSheltered = true;
    haptic(app, 0.5f, 60);
    if (v.seat) app.game.notify(HandInput::get().on() ? "You are riding along. Point at the screen for SEATS AND LOCKER." : "You are riding along. X: seats and locker.");
    else app.game.notify(HandInput::get().on() ? "Left fist flies, right palm turns and climbs. Point at the screen for SEATS AND LOCKER." : "Left stick flies. Right stick turns, climbs and descends. X: seats and locker.");
    LOGI("vertibird: a bordo, asiento %d, en (%.0f %.0f %.0f)", v.seat, v.craft.pos[0], v.craft.pos[1], v.craft.pos[2]);
}

// Con el jugador a los mandos: mueve el aparato y lleva la vista con él. false: no está a bordo
bool pilotVertibird(App& app, const XrActionStateVector2f& mv, const XrActionStateVector2f& tv, bool aHeld, bool use, float headYaw, const XrVector3f& headPos, float dt) {
    VertibirdView& v = app.vertibird;
    f3::Vertibird& c = v.craft;
    if (!c.aboard) return false;
    // Otro lo ha movido de sitio (una partida cargada, un viaje): el aparato se queda atrás
    if (app.headToPlayer || !app.exterior.active() || app.exterior.worldId() != v.world) {
        leaveSeat(app), c.leave();
        LOGI("vertibird: el jugador ya no está en él");
        return false;
    }
    const bool guest = visiting(app), flies = v.seat == 0;
    // which < 0: se subió al del anfitrión. El propio no vale en la partida de otro, ni al revés
    if (v.which < 0 ? !guest || !followFriend(app, 0, dt, !flies) : guest) {
        // El anfitrión se lo ha llevado (ha entrado en un sitio, lo ha quitado): al suelo, sin caerse
        leaveSeat(app), c.leave();
        float floor;
        if (app.exterior.groundHeight(app.player[0], app.player[1], app.player[2] + 100, app.player[2] - 30000, floor)) app.player[2] = floor;
        app.headToPlayer = true, app.velZ = 0, app.onGround = true;
        LOGI("vertibird: el anfitrión ya no lo tiene");
        return false;
    }
    const bool hands = HandInput::get().on(), free = !menuInFront(app) && !app.game.movementLocked();
    f3::VertibirdInput in;
    if (free && flies) {
        const auto axis = [](float x) { return std::fabs(x) < 0.18f ? 0.0f : (x - std::copysign(0.18f, x)) / 0.82f; };
        if (mv.isActive) in.forward = axis(mv.currentState.y), in.side = axis(mv.currentState.x);
        if (tv.isActive) in.turn = axis(tv.currentState.x);
        if (hands) in.lift = HandInput::get().out().lift;
        else if (app.jumpHeld) in.lift = 1;
        else if (aHeld && c.flying) in.lift = -1;
        // Subir y girar van en el mismo stick: cuenta lo que más se empuja
        else if (tv.isActive && std::fabs(tv.currentState.y) > std::fabs(tv.currentState.x)) in.lift = axis(tv.currentState.y), in.turn = 0;
    }
    const float step = !free || menuInFront(app) ? 0 : dt * (app.systemsUp ? app.combat.timeScale() : 1.0f);
    const f3::VertibirdWorld w = vertibirdWorld(app);
    using Note = f3::Vertibird::Note;
    // De anfitrión sin los mandos, lo lleva el invitado; y mientras no los coge, o si no los tiene nadie, se queda quieto en el aire
    const f3::CabinCrew::Who pilot = app.help.crew().pilot();
    const bool led = !flies && (guest || (pilot > f3::CabinCrew::kMe && followFriend(app, pilot - f3::CabinCrew::kFriend, dt)));
    const Note note = led ? Note::kNone : c.update(in, step, w);
    if (note == Note::kTookOff || note == Note::kLanded) {
        haptic(app, 0.5f, 120);
        if (const f3::Record* s = app.esm->byEditorId(note == Note::kLanded ? "OBJVertibirdLand" : "OBJVertibirdTakeoff")) f3a::sound(s->formId, c.pos);
        LOGI("vertibird: %s en (%.0f %.0f %.0f)", note == Note::kLanded ? "se posa" : "despega", c.pos[0], c.pos[1], c.pos[2]);
        v.useFree = false;
    }
    v.ask = std::max(0.0f, v.ask - dt);
    if (note == Note::kNoRoom && v.ask <= 0) app.game.notify("You cannot land here."), v.ask = 5;
    if (note == Note::kBorder) atBorder(app);
    // Bajar: con el botón de usar, posado y después de soltarlo
    const bool press = hands ? use : aHeld;
    // El menú de a bordo: con X, y quien no pilota, volando, también con el botón de usar
    const bool x = !hands && app.reloadHeld;
    if (free && ((x && !v.xPressed) || (press && !v.pressed && c.flying && !flies && !app.radio.pointed))) openCabin(app);
    v.pressed = press, v.xPressed = x;
    const bool out_ = std::exchange(v.getOut, false) && free;
    if (c.flying || !free) v.useFree = false;  // el que cierra un menú no vale para bajar
    else if (!press && !out_) v.useFree = true;
    else if ((v.useFree || out_) && free) {
        v.useFree = false;
        if (float out[3]; c.exitSpot(w, out, v.seat == 1)) {
            leaveSeat(app);
            std::memcpy(app.player, out, sizeof out);
            app.playerYaw = c.yaw, app.headToPlayer = true, app.velZ = 0, app.onGround = true, app.useLatched = true, app.useTaken = true;
            LOGI("vertibird: baja en (%.0f %.0f %.0f)", out[0], out[1], out[2]);
            return false;
        }
        app.game.notify("There is no room to get out here.");
    }
    // Los ojos, en el sitio del piloto. La cabeza se mueve dentro de la cabina lo que se mueva en la sala
    if (!v.anchored) {
        v.anchored = true, v.turned = f3::kVertibirdSeats[v.seat].turn - headYaw;
        v.anchor[0] = headPos.x, v.anchor[1] = headPos.y, v.anchor[2] = headPos.z;
    }
    app.playerYaw = std::remainder(c.yaw + v.turned, 6.2831853f);
    float eye[3], now[3];
    c.toWorld(f3::kVertibirdSeats[v.seat].eye, eye);
    stageToWorld(app, XrVector3f{v.anchor[0], v.anchor[1], v.anchor[2]}, now);
    for (int k = 0; k < 3; ++k) app.player[k] += eye[k] - now[k];
    app.moveVel[0] = app.moveVel[1] = 0, app.velZ = 0;
    app.gait.stop();
    app.onGround = true;
    app.swim.swimming = app.swim.wading = app.swim.underwater = false;
    app.clicks.crouched = false, app.squat = 0;
    app.aimedExtDoor = {}, app.aimedUsable = 0, app.aimedOrigami = nullptr;
    app.useLatched = use;
    app.game.setAim(0, false, c.flying || (flies && c.power < f3::Vertibird::kReadyPower) ? std::string() : std::string("Get out"));
    return true;
}

// Cada fotograma, con alguien dentro o sin nadie: que esté si se ha pedido, su ruido y sus piezas
void updateVertibird(App& app, float dt) {
    VertibirdView& v = app.vertibird;
    f3::Vertibird& c = v.craft;
    const bool guest = visiting(app);
    updateCrew(app);
    // Dónde está cada uno va con la partida: al cargar una que tenga el pedido, sigue pedido
    f3::GameWorld* gw = guest || app.coop.active() || !app.game.active() ? nullptr : app.game.world();
    if (gw && v.loads != gw->loads()) {
        v.loads = gw->loads();
        if (c.aboard) leaveSeat(app);
        c.leave();
        if (gw->vertibirds.moved[0].world) app.options.vertibird = true;
    }
    if (guest) v.which = -1;  // el del anfitrión no es ninguno de los suyos, y al volver no se apunta
    else if (v.which < 0) {
        if (c.aboard) leaveSeat(app);
        c.leave(), v.which = 0;
    }
    const uint32_t place = app.exterior.active() ? app.exterior.worldId() : 0;
    if (gw && !app.options.vertibird && !(c.aboard && v.which == 0)) {
        if (c.here && !c.aboard && v.which == 0) c.leave();
        gw->vertibirds.moved[0] = {};
    }
    const bool can = gw && place;
    if (guest && !c.aboard && (!app.game.active() || !followHost(app, dt)) && c.here) c.leave();
    if (!can) v.others.clear();
    if (!can && !c.here && !v.voice) return;  // con el ruido aún puesto, sigue hasta callarlo
    if (c.here && !c.aboard && !guest) {
        const float far = std::hypot(c.pos[0] - app.player[0], c.pos[1] - app.player[1]);
        // Vuelve a estar al acercarse a donde se quedó. Con otro más cerca, el que cuenta es ese, cuando a este se le paran las hélices
        if (!can || place != v.world || far > 14000) c.leave();
        else if (c.power <= 0 && gw->vertibirds.nearest(place, app.player, far - 300, v.which) >= 0) c.leave();
    }
    if (!c.aboard) v.ask = std::max(0.0f, v.ask - dt);
    const bool close = can && gw->vertibirds.nearest(place, app.player, f3::VertibirdFleet::kSeen) >= 0;
    if (close || (can && app.options.vertibird) || (guest && c.here)) {
        v.load(app.gameData);
        v.upload([](const f3::Image& im) { return makeTexture(im); }, [](const f3::CellScene& sc, size_t mi, size_t si) {
            return makeGpuShape(sc.models[mi].shapes[si], int(si), false, sc.shapeTexture[mi][si], sc.textures);
        });
        // El de los ajustes: se posa cerca, si no hay ya otro a mano
        if (can && app.options.vertibird && !gw->vertibirds.moved[0].world && v.ready() && !c.aboard && v.ask <= 0 && !app.loading.active() && app.exterior.ready(app.player) && app.onGround) {
            v.ask = 3;
            f3::Vertibird called;
            if (gw->vertibirds.nearest(place, app.player, 3500) >= 0) {
                if (!v.refused) app.game.notify("A Vertibird is waiting nearby.");
                v.refused = true;
            } else if (called.call(app.player, app.playerYaw, vertibirdWorld(app))) {
                gw->vertibirds.leave(0, place, called.pos, called.yaw), v.refused = false;
                if (c.power <= 0) c.leave();
                app.game.notify("A Vertibird is waiting nearby.");
                LOGI("vertibird: posado en (%.0f %.0f %.0f), a %.0f del jugador", called.pos[0], called.pos[1], called.pos[2], std::hypot(called.pos[0] - app.player[0], called.pos[1] - app.player[1]));
            } else if (!v.refused) {
                v.refused = true;
                app.game.notify("There is no flat ground for a Vertibird here.");
            }
        }
        if (can && v.ready() && !c.here)
            if (const int i = gw->vertibirds.nearest(place, app.player, f3::ParkedVertibird::kNear); i >= 0) {
                c.park(gw->vertibirds.at(i)), v.world = place, v.which = i;
                LOGI("vertibird: el %d (%s), en (%.0f %.0f %.0f)", i, i ? f3::kVertibirdSpots[i - 1].place : "pedido", c.pos[0], c.pos[1], c.pos[2]);
            }
    }
    if (!app.options.vertibird) v.refused = false;
    if (c.here && !c.aboard && !guest && !menuInFront(app)) c.update({}, dt, {});  // se le paran las hélices
    if (gw && c.here && !c.flying) gw->vertibirds.leave(v.which, v.world, c.pos, c.yaw);
    v.others.clear();
    if (can && v.ready())
        for (int i = 0; i < f3::VertibirdFleet::kCount; ++i)
            if (const f3::ParkedVertibird p = gw->vertibirds.at(i); !(c.here && i == v.which) && p.world == place && std::hypot(p.pos[0] - app.player[0], p.pos[1] - app.player[1]) < f3::VertibirdFleet::kSeen) v.others.push_back(p);
    const float hub[3] = {0, -149, 440};
    float at[3];
    c.toWorld(hub, at);
    if (app.esm) f3a::engine(*app.esm, "OBJVertibirdBladesALP", at, c.here ? c.power * (c.aboard ? 0.55f : 1.0f) : 0, v.voice, v.voiceGain);
    if (app.exterior.active()) v.pose(app.eyeWorld, craftLight(app, c));
}

void updatePlayer(App& app, XrTime now, float headYaw, const XrVector3f& headPos) {
    XrActiveActionSet aas{app.actionSet, XR_NULL_PATH};
    XrActionsSyncInfo si{XR_TYPE_ACTIONS_SYNC_INFO};
    si.countActiveActionSets = 1;
    si.activeActionSets = &aas;
    xrSyncActions(app.session, &si);
    {
        HandInputFrame f;
        f.space = app.space, f.time = now, f.dt = app.frameDt;
        f.head[0] = headPos.x, f.head[1] = headPos.y, f.head[2] = headPos.z, f.headYaw = headYaw;
        f.menu = menuInFront(app);
        f.vats = app.systemsUp && app.combat.vatsActive();
        const bool pip = pipboyCapturesInput(app.pip) && app.pip.character;
        f.look[0] = app.lookStage[0], f.look[1] = app.lookStage[1], f.look[2] = app.lookStage[2];
        f.pointer = f.menu ? app.menuRayOn : app.radio.pointed;
        f.pip = pip && app.pip.character->menus().kind() == f3::CharacterMenus::kPipBoy;
        f.pipWrist = f.pip && !app.pip.floatingSet;
        f.map = pip && (app.pip.character->menus().mapShown() || app.pip.character->menus().questsShown());
        f.still = app.game.movementLocked();
        f.armed = app.weaponShown, f.squat = app.squat;
        f.near = app.grabNear, f.seated = app.sittingDown, f.support = app.hands.twoHanded();
        f.mayFly = (app.jetpack || app.options.rescueFlight) && !app.vertibird.craft.aboard, f.flying = app.fly.flying || app.vertibird.craft.aboard, f.craft = app.vertibird.craft.aboard, f.rest = app.options.rest;
        for (int h = 0; h < 2; ++h) f.busy[h] = app.loose.held(h ? 0 : 1) != 0 || app.hands.stimHand() == h || (app.systemsUp && app.combat.combat()->grabbingBody() && app.dragHand == h);
        f.focused = app.state == XR_SESSION_STATE_FOCUSED;
        updateHandRest(app);
        if (HandInput::get().update(app.session, f)) {
            haptic(app, 0.3f, 60);
            if (!HandInput::get().on()) app.squat = app.clicks.crouched ? 1.0f : 0.0f;
        }
        // Con la palma se queda a cualquier altura; para el juego va agachado desde la mitad
        if (const float s = HandInput::get().out().squat; s >= 0) app.squat = s, app.clicks.crouched = s > (app.clicks.crouched ? 0.4f : 0.5f);
        if (f.pip && HandInput::get().out().closePip) app.pip.character->closeMenu();
    }
    readJump(app);
    XrActionStateGetInfo gi{XR_TYPE_ACTION_STATE_GET_INFO};
    XrActionStateVector2f mv{XR_TYPE_ACTION_STATE_VECTOR2F}, tv{XR_TYPE_ACTION_STATE_VECTOR2F};
    gi.action = app.moveAction;
    HandInput::get().stick(app.session, &gi, &mv);
    gi.action = app.turnAction;
    HandInput::get().stick(app.session, &gi, &tv);

    XrActionStateBoolean use{XR_TYPE_ACTION_STATE_BOOLEAN}, fire{XR_TYPE_ACTION_STATE_BOOLEAN};
    gi.action = app.useAction;
    HandInput::get().boolean(app.session, &gi, &use);
    gi.action = app.fireAction;
    HandInput::get().boolean(app.session, &gi, &fire);
    // El gatillo también activa. Con el puntero de depuración encendido marca, y esa pulsación, hasta soltarla, no
    // activa, no elige y no dispara
    const bool trigger = fire.isActive && fire.currentState;
    if (trigger && !app.triggerDown)
        app.triggerMarks = app.markPressed = app.pointerOn && laserWorks(app) && !menuInFront(app);
    if (!trigger) app.triggerMarks = false;
    if (trigger && !app.triggerDown) app.triggerUses = triggerIsForUse(app);
    const bool talk = talkWithTap(app, trigger && !app.triggerMarks, trigger && !app.triggerDown);
    app.triggerDown = trigger;
    // Reservar la pulsación completa para el descenso: al aterrizar no activa una puerta ni recoge objetos.
    const bool rawA = use.isActive && use.currentState;
    if (!rawA) app.descending = false;
    else if (!app.aDown && app.fly.flying && !HandInput::get().on() && (app.jetpack || app.options.rescueFlight) &&
             !menuInFront(app) && !app.game.movementLocked()) app.descending = true;
    const bool aHeld = rawA && !app.descending;
    const bool aPressed = aHeld && !app.aDown;
    app.aDown = aHeld;
    bool usePressed = aHeld || (trigger && !app.triggerMarks);
    const bool useHeld = usePressed;
    // Partida: con un menú abierto, A y el gatillo eligen (no abren puertas) y los sticks mueven la selección.
    // Con los controles desactivados (CG00: el jugador es un recién nacido) el stick no anda.
    app.gameInput.select = usePressed;
    app.gameInput.stickY = 0;
    app.gameInput.stickX = 0;
    if (mv.isActive && std::fabs(mv.currentState.x) > std::fabs(app.gameInput.stickX)) app.gameInput.stickX = mv.currentState.x;
    if (tv.isActive && std::fabs(tv.currentState.x) > std::fabs(app.gameInput.stickX)) app.gameInput.stickX = tv.currentState.x;
    if (mv.isActive && std::fabs(mv.currentState.y) > std::fabs(app.gameInput.stickY)) app.gameInput.stickY = mv.currentState.y;
    if (tv.isActive && std::fabs(tv.currentState.y) > std::fabs(app.gameInput.stickY)) app.gameInput.stickY = tv.currentState.y;
    app.fireHeld = trigger && !app.triggerMarks;
    // X recarga (con el Pip-Boy cerrado; abierto, X va al mapa)
    {
        XrActionStateBoolean x{XR_TYPE_ACTION_STATE_BOOLEAN};
        gi.action = app.pip.tabAction;
        app.reloadHeld = app.pip.tabAction != XR_NULL_HANDLE && !app.pip.open &&
                         XR_SUCCEEDED(HandInput::get().boolean(app.session, &gi, &x)) && x.isActive && x.currentState;
    }
    {
        // V.A.T.S.: gatillo izquierdo; mientras está activo, el stick derecho elige y los sticks no mueven
        XrActionStateBoolean vb{XR_TYPE_ACTION_STATE_BOOLEAN};
        gi.action = app.vatsAction;
        app.vatsHeld = XR_SUCCEEDED(HandInput::get().boolean(app.session, &gi, &vb)) && vb.isActive && vb.currentState;
        app.rightStick[0] = tv.isActive ? tv.currentState.x : 0.0f;
        app.rightStick[1] = tv.isActive ? tv.currentState.y : 0.0f;
        app.leftStick[0] = mv.isActive ? mv.currentState.x : 0.0f;
        app.leftStick[1] = mv.isActive ? mv.currentState.y : 0.0f;
        if (app.systemsUp && app.combat.vatsActive()) mv.isActive = tv.isActive = XR_FALSE;
    }
    if (app.title.active()) {
        // Pantalla de título: los sticks eligen, A o el gatillo aceptan, B vuelve; no se anda ni se usa nada
        XrActionStateBoolean bb{XR_TYPE_ACTION_STATE_BOOLEAN};
        gi.action = app.pip.backAction;
        app.titleBack = XR_SUCCEEDED(HandInput::get().boolean(app.session, &gi, &bb)) && bb.isActive && bb.currentState;
        bb = {XR_TYPE_ACTION_STATE_BOOLEAN};
        gi.action = app.pip.moreAction;
        app.titleMore = XR_SUCCEEDED(HandInput::get().boolean(app.session, &gi, &bb)) && bb.isActive && bb.currentState;
        app.gameInput.select = usePressed;
        usePressed = false;
        mv.isActive = tv.isActive = XR_FALSE;
    }
    if (app.loading.active()) {  // detrás de la pantalla de carga no se oye ningún botón
        if (!app.video.active()) usePressed = false;
        app.gameInput.select = false;
        app.gameInput.stickX = app.gameInput.stickY = 0;
        mv.isActive = tv.isActive = XR_FALSE;
    }
    if (app.video.active()) {
        // Vídeo: A o el gatillo lo saltan; no se anda ni se usa nada
        app.videoSkip = usePressed;
        usePressed = false;
        app.gameInput.select = false;
        mv.isActive = XR_FALSE;
    }
    bool sysMenu = app.raceMenu.isOpen() || pipboyCapturesInput(app.pip);
    // La pulsación que salta un vídeo o elige en un menú no activa además lo de delante al cerrarse: saltar "9 years
    // later" hablaba con el padre antes de tiempo
    if (!useHeld) app.useTaken = false;
    else if (app.title.active() || app.loading.active() || app.video.active() || app.game.menuOpen() || sysMenu ||
             (app.systemsUp && app.combat.vatsActive())) app.useTaken = true;
    else if (aPressed && !app.useTaken && app.game.active() && app.game.world() &&
             app.game.world()->skipDialogueLine())
        app.useTaken = true;
    if (app.useTaken || (!aHeld && !app.triggerUses)) usePressed = false;
    if (talk && !app.useTaken && !app.title.active() && !app.loading.active() && !app.video.active() && !app.game.menuOpen() && !sysMenu) usePressed = true;
    if (app.game.menuOpen() || app.game.movementLocked() || sysMenu) mv.isActive = XR_FALSE;
    if (sysMenu) tv.isActive = XR_FALSE;

    float dt = app.lastTime ? float(double(now - app.lastTime) * 1e-9) : 0.0f;
    app.lastTime = now;
    app.frameDt = dt;
    if (dt > 0.1f) dt = 0.1f;
    if (!app.sceneryFrom) app.animTime += app.systemsUp ? dt * app.combat.timeScale() : dt;  // V.A.T.S. para o frena el mundo
    if (app.exterior.active()) app.exterior.animate(dt), app.exterior.animateFaces(app.player, dt);
    if (app.ready && app.loaded && !app.exterior.active()) {
        app.doorAnim.update(app.loaded->scene, dt, &app.loaded->collision);  // puertas que se mueven
        faceAnimFrame(app.loaded->scene, app.models, app.player, dt);  // parpadeo, mirada y labios
    }

    readClicks(app, dt);
    // Agacharse (clic del stick izquierdo, cambia cada vez): la vista baja poco a poco
    {
        if (app.bodyUp && app.body && app.seatLoaded != app.seatKf) {
            app.seatLoaded = app.seatKf;
            if (!f3::loadPlayerSeat(*app.gameData, app.seatKf, *app.body) && !app.seatKf.empty()) LOGE("asiento: falta %s", app.seatKf.c_str());
        }
        const float smooth = std::min(1.0f, dt * 6.0f);
        app.viewScale += (playerSize(app) - app.viewScale) * smooth;
        const f3::PlayerBody* b = app.bodyUp ? app.body.get() : nullptr;
        float drop = 0;
        if (app.sittingDown) drop = b && b->seat ? b->eyeHeight - b->seatEye[2] : 40.0f;
        else drop = app.squat * (b && b->crouchDrop > 1 ? b->crouchDrop : 50.0f);
        app.poseDrop += (drop - app.poseDrop) * (HandInput::get().out().squat >= 0 ? std::min(1.0f, dt * 14.0f) : smooth);  // con la palma, detrás de la mano
        // Niño o bebé: los ojos a esa proporción de la altura que tendrían de adulto, siguiendo a la cabeza sin retraso
        const float eyeUnits = headPos.y * kUnitsPerMeter + app.heightOffset;
        app.crouchView = app.poseDrop * app.viewScale + eyeUnits * (1.0f - app.viewScale);
    }

    if (pilotVertibird(app, mv, tv, aHeld, usePressed, headYaw, headPos, dt)) return;

    // Girar alrededor de la cabeza (no del centro de la zona de juego): se recoloca al jugador para que la
    // cabeza quede en el mismo sitio del mundo después del giro.
    float headBefore[3];
    stageToWorld(app, headPos, headBefore);
    float tx = tv.isActive ? tv.currentState.x : 0.0f;
    if (app.snapTurn) {
        if (std::fabs(tx) > 0.7f && !app.snapLatched) {
            app.playerYaw += tx > 0 ? -0.785398f : 0.785398f;
            app.snapLatched = true;
        } else if (std::fabs(tx) < 0.3f) {
            app.snapLatched = false;
        }
    } else if (std::fabs(tx) > 0.15f) {
        app.playerYaw -= tx * 2.0f * app.options.turnGain() * dt;  // ~115°/s a tope, sin tocar la sensibilidad
    }

    {
        float headAfter[3];
        stageToWorld(app, headPos, headAfter);
        app.player[0] += headBefore[0] - headAfter[0];
        app.player[1] += headBefore[1] - headAfter[1];
    }

    // Andar en la dirección de la cabeza (en horizontal)
    float dx = 0, dy = 0;
    float stickMag = 0;
    if (mv.isActive) stickMag = std::hypot(mv.currentState.x, mv.currentState.y);
    if (app.sittingDown) {
        if (!mv.isActive) app.standArmed = false, app.standHold = 0;  // menú o controles quitados: no cuenta
        else if (stickMag < 0.25f) app.standArmed = true, app.standHold = 0;
        else if (app.standArmed && stickMag > 0.6f) app.standHold += dt;
        else app.standHold = 0;
        if (app.standHold < 0.3f) mv.isActive = XR_FALSE;  // aún sentado: el stick no anda
        if (app.standPressed) app.game.standUp();
        app.standPressed = false;
    }
    if (mv.isActive) {
        // Anda, o corre si se ha encendido con el stick derecho (moveSpeed). La dirección, la del stick
        const float speed = moveSpeed(app, stickMag, dt);
        if (speed > 0) {
            const float x = mv.currentState.x / stickMag, y = mv.currentState.y / stickMag;
            // En el espacio STAGE, adelante es -Z rotado por headYaw. En el juego, adelante (yaw 0) es +Y.
            float yaw = app.playerYaw + headYaw;
            float fx = -std::sin(yaw), fy = std::cos(yaw);   // adelante en el juego
            float rx = std::cos(yaw), ry = std::sin(yaw);    // derecha en el juego
            dx = (fx * y + rx * x) * speed * dt;
            dy = (fy * y + ry * x) * speed * dt;
        }
    } else {
        app.gait.stop();
    }
    if (app.sittingDown && (dx != 0 || dy != 0)) {  // se levanta y anda
        app.sittingDown = false;
        app.game.standUp();
    }
    app.moveVel[0] = dt > 0 ? dx / dt : 0.0f;
    app.moveVel[1] = dt > 0 ? dy / dt : 0.0f;
    // Las colisiones van donde está la cabeza (el cuerpo debajo), no en el centro de la zona de juego
    float head[3];
    if (app.headToPlayer) {
        if (app.systemsUp) app.combat.combat()->playerArrived();
        // Al llegar (puerta, asiento, guion) se mira hacia donde dice el juego. playerYaw solo gira la zona de juego:
        // la vista es playerYaw + headYaw, así que si la cabeza no miraba al frente de la zona de juego (en el sofá,
        // casi nunca) se llegaba girado eso mismo, p. ej. 90 grados en el pupitre del examen. Se descuenta.
        app.playerYaw -= headYaw;
    }
    stageToWorld(app, headPos, head);
    if (app.headToPlayer) {
        // Si el jugador no está en el centro de su zona de juego, la cabeza (y el cuerpo, que va debajo) podría
        // aparecer dentro de una pared: se desplaza todo para que la cabeza quede en el punto de inicio.
        app.player[0] -= head[0] - app.player[0];
        app.player[1] -= head[1] - app.player[1];
        stageToWorld(app, headPos, head);
        app.headToPlayer = false;
        if (app.sittingDown) app.seatPlace = true;
    }
    // Sentado en un mueble: los ojos, donde los deja la postura de ese asiento (el sitio del mueble es el del cuerpo)
    if (app.sittingDown && app.seatPlace && app.bodyUp && app.body && app.body->seat) {
        const float yaw = -app.cine.yaw, c = std::cos(yaw), sn = std::sin(yaw);
        const float ex = app.body->seatEye[0] * app.viewScale, ey = app.body->seatEye[1] * app.viewScale;
        app.player[0] += app.cine.pos[0] + c * ex - sn * ey - head[0];
        app.player[1] += app.cine.pos[1] + sn * ex + c * ey - head[1];
        stageToWorld(app, headPos, head);
        app.seatPlace = false;
    }
    float offX = head[0] - app.player[0], offY = head[1] - app.player[1];
    if (app.exterior.active()) {
        // Exterior: hasta que llega la celda del jugador, se espera quieto (sin caer)
        float body[3] = {app.player[0] + offX, app.player[1] + offY, app.stepEase.feet(app.player[2])};
        if (app.exterior.ready(body) && dt > 0 && !app.sittingDown) {
            const float was[3] = {body[0], body[1], body[2]};
            float ground;
            if (app.exteriorSnap && app.exterior.groundHeight(body[0], body[1], 1e6f, -1e6f, ground)) {
                app.player[2] = body[2] = ground;
                app.exteriorSnap = false;
            }
            if (!jumpFlies(app)) jump(app);
            const float from[3] = {body[0], body[1], body[2]};
            bool onFoot = app.onGround;
            if (flyMove(app, body, dx, dy, dt)) onFoot = false;
            else if (swimMove(app, body, dx, dy, dt)) app.onGround = onFoot = false;
            else app.onGround = app.exterior.move(body, dx, dy, app.velZ, dt), onFoot = onFoot && app.onGround;
            const float to[3] = {body[0], body[1], body[2]};
            app.extras.collide(body, app.velZ, app.onGround);
            app.vertibird.craft.collide(body);
            for (const f3::ParkedVertibird& p : app.vertibird.others) {
                f3::Vertibird still;
                still.park(p), still.collide(body);
            }
            if (const f3::Worldspace* ws = app.exterior.world(); ws && ws->border().hold(was, body)) atBorder(app);
            app.loose.walk(dt, was, body, dx, dy);
            app.player[0] = body[0] - offX;
            app.player[1] = body[1] - offY;
            app.player[2] = easedFeet(app, from, to, body[2], onFoot, dt);
        }
    } else if (app.ready && app.loaded && dt > 0 && app.sittingDown) {
        // Sentado: no se mueve ni cae
    } else if (app.ready && app.loaded && dt > 0) {
        float body[3] = {app.player[0] + offX, app.player[1] + offY, app.stepEase.feet(app.player[2])};
        const float was[3] = {body[0], body[1], body[2]};
        if (!jumpFlies(app)) jump(app);
        const float from[3] = {body[0], body[1], body[2]};
        bool onFoot = app.onGround;
        if (flyMove(app, body, dx, dy, dt)) onFoot = false;
        else if (swimMove(app, body, dx, dy, dt)) app.onGround = onFoot = false;
        else app.onGround = app.loaded->collision.move(body, dx, dy, app.velZ, dt), onFoot = onFoot && app.onGround;
        const float to[3] = {body[0], body[1], body[2]};
        app.extras.collide(body, app.velZ, app.onGround);
        app.loose.walk(dt, was, body, dx, dy);
        app.player[0] = body[0] - offX;
        app.player[1] = body[1] - offY;
        app.player[2] = easedFeet(app, from, to, body[2], onFoot, dt);
        if (app.player[2] < app.loaded->scene.spawn[2] - 4096) {  // se ha caído del mundo: vuelta al inicio
            std::memcpy(app.player, app.loaded->scene.spawn, sizeof(app.player));
            app.velZ = 0;
        }
    } else {
        app.player[0] += dx;
        app.player[1] += dy;
    }
    if (dt > 0) waterEffects(app, dt), playerSounds(app, dt);

    // Puertas: la que se mira de cerca; gatillo o A para cruzarla
    if (app.exterior.active() && app.exterior.ready(app.player)) {
        float eye[3];
        stageToWorld(app, headPos, eye);
        eye[2] = app.player[2];
        f3x::ExteriorView::DoorRef aimed = app.exterior.aimedDoor(eye, app.playerYaw + headYaw);
        if (aimed.valid() && aimed != app.aimedExtDoor) haptic(app, 0.25f, 30);
        app.aimedExtDoor = aimed;
        app.aimedOrigami = nullptr;
        uint32_t usable = !aimed.valid() ? aimedUsable(app, eye, headYaw, headPos) : 0;
        if (!usable && !aimed.valid()) usable = usableAhead(app, headYaw, headPos);
        if (usable && usable != app.aimedUsable) haptic(app, 0.25f, 30);
        app.aimedUsable = usable;
        bool board = false;
        {
            const f3::Door* door = app.exterior.door(aimed);
            const float look[2] = {-std::sin(app.playerYaw + headYaw), std::cos(app.playerYaw + headYaw)};
            board = !door && !usable && app.vertibird.ready() && app.vertibird.craft.within(eye, look);
            setAimed(app, door ? door->refId : usable, eye, app.playerYaw + headYaw, board ? visiting(app) ? "Board Vertibird" : "Fly Vertibird" : std::string());
        }
        bool pressed = usePressed;
        if (pressed && !app.useLatched && board) boardVertibird(app);
        else if (pressed && !app.useLatched && aimed.valid()) useExteriorDoor(app, aimed);
        else if (pressed && !app.useLatched && usable && app.game.activate(usable)) haptic(app, 0.5f, 60);
        else if (pressed && !app.useLatched && !usable && tryDrink(app, app.playerYaw + headYaw)) haptic(app, 0.4f, 80);
        app.useLatched = pressed;
    } else if (app.ready && app.loaded) {
        float eye[3];
        stageToWorld(app, headPos, eye);
        eye[2] = app.player[2];  // la altura se compara desde los pies
        int aimed = f3::aimedInteriorDoor(app.loaded->scene, eye, app.playerYaw + headYaw);
        // Objetos de la partida que se activan (el libro de CG01) y personas
        uint32_t usable = aimedUsable(app, eye, headYaw, headPos);
        // Puerta y persona a la vez: la más cercana. Antes ganaba siempre la puerta (llega más lejos), y no se podía
        // hablar con quien estaba junto a una, como Butch en el pasillo del examen
        if (aimed >= 0 && usable) {
            const f3::Door& d = app.loaded->scene.doors[size_t(aimed)];
            float c[3];
            f3::doorAimPoint(app.loaded->scene, d, eye, c);
            float u[3];
            if (app.game.world() && app.game.world()->refPos(usable, u) &&
                std::hypot(u[0] - eye[0], u[1] - eye[1]) < std::hypot(c[0] - eye[0], c[1] - eye[1]))
                aimed = -1;
            else
                usable = 0;
        }
        const f3::OrigamiSpot* figure = origamiAhead(app, headYaw, headPos, usable || aimed >= 0);
        if (figure) usable = 0, aimed = -1;
        if (figure && figure != app.aimedOrigami) haptic(app, 0.25f, 30);
        app.aimedOrigami = figure;
        const f3::OrigamiNote* note = figure ? f3::origamiNote(figure->figure) : nullptr;
        if (!usable && aimed < 0 && !figure) usable = usableAhead(app, headYaw, headPos);
        if (usable && usable != app.aimedUsable) haptic(app, 0.25f, 30);
        app.aimedUsable = usable;
        if (aimed >= 0 && aimed != app.aimedDoor) haptic(app, 0.25f, 30);  // aviso suave: se puede usar
        app.aimedDoor = aimed;
        setAimed(app, aimed >= 0 ? app.loaded->scene.doors[size_t(aimed)].refId : usable, eye, app.playerYaw + headYaw, note ? std::string("Read ") + note->title : std::string());
        bool pressed = usePressed;
        if (pressed && !app.useLatched && note) {
            if (app.game.readNote(note->figure, note->title, f3::origamiNoteText(*note))) haptic(app, 0.5f, 60);
        } else if (pressed && !app.useLatched && aimed >= 0) useDoor(app, app.loaded->scene.doors[size_t(aimed)]);
        else if (pressed && !app.useLatched && usable && app.game.activate(usable)) haptic(app, 0.5f, 60);
        else if (pressed && !app.useLatched && aimed < 0 && !usable && tryDrink(app, app.playerYaw + headYaw))
            haptic(app, 0.4f, 80);
        app.useLatched = pressed;
    }
}

// Cámara del jugador animada (CG00: el recién nacido; Zeta: el rayo que lo sube, la mesa de la sonda). La cabeza va
// donde diga el nodo de la cámara y el giro se pone una vez, al empezar: a partir de ahí se mira con la cabeza de verdad
// (girar la vista sola marea).
void updateCine(App& app, float headYaw, const XrVector3f& headPos) {
    const bool here = app.exterior.active() ? app.exterior.ready(app.player) : app.ready;
    // Fuera, solo las largas (el rayo de la baliza, 27 s): empujar a un brahmin son 0,7 s y no puede llevarse la cabeza
    const float lasts = app.idles.length(0x14);
    const bool want = app.game.active() && here && !app.move.wanted && app.idles.playing(0x14) && app.gameData &&
                      (!app.exterior.active() || lasts < 0 || lasts > 2 || app.cine.on);
    if (!want) {
        // De la altura de la cámara al suelo de donde empezó, salvo que lo acaben de mover (ya está en su sitio)
        if (app.cine.on && !app.cine.moved) app.player[2] = app.cine.camera.base[2];
        app.cine.on = app.cine.moved = app.cine.centered = false;
        return;
    }
    if (!app.cameraSkeleton) {
        app.cameraSkeleton = std::make_shared<f3::NifModel>();
        std::vector<uint8_t> buf;
        if (app.gameData->read("meshes\\characters\\_1stperson\\skeleton.nif", buf)) f3::loadNif(buf.data(), buf.size(), *app.cameraSkeleton);
    }
    const int cam = app.cameraSkeleton->findNode("Camera1st");
    std::vector<f3::NifXform> w;
    if (cam < 0 || !app.idles.pose(0x14, *app.cameraSkeleton, app.animTime, w)) return;
    const f3::NifXform& x = w[size_t(cam)];
    if (!app.cine.on || app.cine.moved) {
        float feet[3];
        if (app.headToPlayer) std::memcpy(feet, app.player, sizeof(feet));  // la cabeza irá ahí, pero todavía no está
        else stageToWorld(app, headPos, feet), feet[2] = app.player[2];
        app.cine.camera.begin(app.cine.pos, app.cine.yaw, app.cine.moved ? app.cine.pos : feet, -(app.playerYaw + headYaw));
        app.cine.moved = false;
    }
    const float c = std::cos(app.cine.camera.yaw), s = std::sin(app.cine.camera.yaw);  // horario desde +Y
    float at[3];
    app.cine.camera.eye(x, at);
    if (!app.cine.on || app.cine.centered) {
        app.cine.on = true;
        app.cine.centered = false;
        app.cine.head = headPos;
        const float fx = c * x.r[1] + s * x.r[4], fy = -s * x.r[1] + c * x.r[4];  // hacia dónde mira (eje Y del nodo)
        app.playerYaw = -std::atan2(fx, fy) - headYaw;
        app.headToPlayer = false;
    }
    const XrVector3f& h = app.cine.head;
    const float ax = h.x * kUnitsPerMeter, ay = -h.z * kUnitsPerMeter;
    const float cy = std::cos(app.playerYaw), sy = std::sin(app.playerYaw);
    app.player[0] = at[0] - (cy * ax - sy * ay);
    app.player[1] = at[1] - (sy * ax + cy * ay);
    app.player[2] = app.cine.camera.stand(at[2], app.heightOffset - app.crouchView + headPos.y * kUnitsPerMeter);
    app.velZ = 0;
}

// Imagen de la celda interior (IMGS) para el programa de los interiores. Fuera, la del tiempo que hace, la misma que
// usa ExteriorView: con ese programa se pintan también el cuerpo, las armas y lo suelto. El juego aplica brillo y contraste a una imagen HDR con su propio ajuste
// de exposición, que aquí no hay: van a la mitad (a ojo, por comprobar en las gafas); la saturación, entera.
void setImageSpace(App& app) {
    std::string cell;
    uint32_t imgs = 0;
    if (!app.exterior.active() && app.ready && app.loaded && app.esm) {
        cell = app.loaded->scene.cellEditorId;
        for (char& c : cell) c = char(std::tolower(uint8_t(c)));
        auto it = app.cellImageSpace.find(cell);
        imgs = it != app.cellImageSpace.end() && it->second ? it->second : app.loaded->scene.imageSpace;
    }
    if (cell != app.gradeCell || imgs != app.gradeImgs) {
        app.gradeCell = cell, app.gradeImgs = imgs;
        f3::ImageSpace is;
        if (imgs && f3::loadImageSpace(*app.esm, imgs, is))
            LOGI("imagen de %s: %08x saturación %.2f contraste %.2f (%.2f) brillo %.2f tinte %.2f %.2f %.2f x%.2f",
                 cell.c_str(), imgs, is.saturation, is.contrast, is.contrastLum, is.brightness, is.tint[0], is.tint[1],
                 is.tint[2], is.tint[3]);
        else is = f3::ImageSpace{};
        app.emissiveMult = app.exposureOff ? 1.0f : std::max(1.0f, is.emissiveMult);
        app.imgTarget = app.exposureOff ? 0.0f : is.targetLum;
        app.imgAdapt = is.eyeAdapt;
        app.exposure.reset();  // otra sala: se mide de golpe
        constexpr float kHalf = 0.5f;
        app.imgCine[0] = std::min(1.5f, is.saturation);
        app.imgCine[1] = std::min(0.6f, std::max(0.1f, is.contrastLum));
        app.imgCine[2] = std::min(1.5f, std::max(0.5f, 1 + (is.contrast - 1) * kHalf));
        app.imgCine[3] = std::min(1.4f, std::max(0.6f, 1 + (is.brightness - 1) * kHalf));
        // El tinte multiplica la luminancia; sin el ajuste de exposición del juego oscurecería (en el Refugio, un
        // tercio): se normaliza para que solo cambie el tono
        const float tl = 0.2126f * is.tint[0] + 0.7152f * is.tint[1] + 0.0722f * is.tint[2];
        for (int k = 0; k < 3; ++k) app.imgGrade[k] = tl > 0.05f ? std::min(2.0f, is.tint[k] / tl) : 1.0f;
        app.imgGrade[3] = tl > 0.05f ? is.tint[3] : 0.0f;
    }
    glUniform4fv(app.uCine, 1, app.imgCine);
    glUniform4fv(app.uCellTint, 1, app.imgGrade);
    const bool outdoors = app.exterior.active();
    glUniform1i(app.uOutdoors, outdoors ? 1 : 0);
    if (outdoors) {
        const f3::SkyState& sky = app.exterior.sky().state();
        glUniform4fv(app.uGrade, 1, sky.grade);
        glUniform1f(app.uGradeOff, sky.gradeOff);
    }
    glUniform1f(app.uExposureG, std::pow(cell.empty() ? 1.0f : app.exposure.gain, 1.0f / 2.2f));
}

// La luz del Pip-Boy: siempre igual de fuerte. La exposición, que aclara las salas oscuras, no es para ella
void setLamp(App& app) {
    const float gain = app.exterior.active() || app.gradeCell.empty() ? 1.0f : std::max(app.exposure.gain, 1.0f);
    app.lampUniforms.set(app.pipSpotOn ? &app.pipSpot : nullptr, std::pow(gain, -1.0f / 2.2f));
}

// Lo que emite luz, por el multiplicador de la imagen de la celda (3 en el Refugio)
// Mapas de brillo y de relieve de una forma, en las unidades 1 y 2 (si no los tiene o no se pudieron leer, sin ellos). bumps:
// está a la distancia a la que se nota el relieve
void useMaps(const App& app, const GpuShape& g, const std::vector<GLuint>& textures, bool bumps = true, bool close = false) {
    const GLuint glow = g.glow >= 0 ? textures[size_t(g.glow)] : 0;
    glUniform1i(app.uHasGlow, glow ? 1 : 0);
    if (glow) glActiveTexture(GL_TEXTURE1), glBindTexture(GL_TEXTURE_2D, glow);
    if (fxgl::relief) {
        const GLuint relief = bumps && g.relief >= 0 ? textures[size_t(g.relief)] : 0;
        glUniform1i(app.uHasRelief, relief ? 1 : 0);
        if (relief) app.mirrorUniforms.set(g.mirror, close && !glow && !g.skinned && !g.blend && !g.hair), glUniform1f(app.uGloss, g.gloss), glActiveTexture(GL_TEXTURE0 + fxgl::kReliefUnit), glBindTexture(GL_TEXTURE_2D, relief);
    }
    glActiveTexture(GL_TEXTURE0);
}
std::array<float, 3> emissiveScaled(const App& app, const float e[3]) {
    return {e[0] * app.emissiveMult, e[1] * app.emissiveMult, e[2] * app.emissiveMult};
}

// Exposición automática: cada pocos fotogramas, con lo que se ve desde los ojos (fuera, nada)
constexpr int kExposureEvery = 8;
void updateExposure(App& app, float dt, const float eye[3], float yaw) {
    app.exposureDt += dt;
    if (app.exterior.active() || !app.ready || !app.loaded || app.imgTarget <= 0) {
        app.exposure.reset();
        return;
    }
    if (app.exposure.adapted >= 0 && ++app.exposureFrame < kExposureEvery) return;
    app.exposureFrame = 0;
    const float lum = f3::sceneLuminance(app.loaded->scene, app.loaded->collision, eye, yaw);
    app.exposure.update(lum, app.exposureDt, app.imgTarget, app.imgAdapt, f3::kMaxExposure);
    app.exposureDt = 0;
}

// Un triángulo que tapa toda la vista: después se pone uColor y la mezcla
void beginFullScreen(App& app) {
    if (!app.fadeProgram) {
        GLuint vs = compile(GL_VERTEX_SHADER, f3x::Stereo::get().vs("#version 300 es\nvoid main() { vec2 p = vec2(float((gl_VertexID & 1) * 4 - 1), "
                                              "float((gl_VertexID & 2) * 2 - 1)); gl_Position = vec4(p, 0.0, 1.0); }").c_str());
        GLuint fs = compile(GL_FRAGMENT_SHADER, "#version 300 es\nprecision mediump float; uniform vec4 uColor; out vec4 o; "
                                                "void main() { o = uColor; }");
        app.fadeProgram = glCreateProgram();
        glAttachShader(app.fadeProgram, vs);
        glAttachShader(app.fadeProgram, fs);
        glLinkProgram(app.fadeProgram);
        app.fadeColor = glGetUniformLocation(app.fadeProgram, "uColor");
        glGenVertexArrays(1, &app.fadeVao);
    }
    glUseProgram(app.fadeProgram);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBindVertexArray(app.fadeVao);
}

void endFullScreen() {
    glBindVertexArray(0);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
}

// Color que tapa la vista (fundidos de los guiones), por encima del mundo y por debajo de los carteles
void drawFade(App& app) {
    float out[4] = {0, 0, 0, 0};
    float tint[3] = {1, 1, 1};  // multiplica la imagen: tiñe sin deslumbrar
    for (size_t i = 0; i < app.effects.size();) {
        float k[4];
        if (!app.effects[i].fx.at(float(app.animTime - app.effects[i].start), k)) {
            app.effects.erase(app.effects.begin() + long(i));
            continue;
        }
        if (app.effects[i].tint > 0) k[3] *= app.effects[i].tint;
        for (int c = 0; c < 3; ++c) out[c] = out[c] * (1 - k[3]) + k[c] * k[3];
        out[3] = out[3] + (1 - out[3]) * k[3];
        if (float t[4]; app.effects[i].tint > 0 && app.effects[i].fx.tintAt(float(app.animTime - app.effects[i].start), t))
            for (int c = 0; c < 3; ++c)
                tint[c] *= 1 + (std::pow(std::clamp(t[c], 0.0f, 1.0f), 2.2f) - 1) * std::clamp(t[3] * app.effects[i].tint, 0.0f, 1.0f);
        ++i;
    }
    if (const float f = app.character ? app.character->deathFade() : 0.0f; f > 0) {  // muerto: a rojo oscuro
        const float k[3] = {0.22f, 0.0f, 0.0f};
        for (int c = 0; c < 3; ++c) out[c] = out[c] * (1 - f) + k[c] * f;
        out[3] = out[3] + (1 - out[3]) * f;
    }
    if (const float f = app.systemsUp ? app.combat.combat()->bulletView().fade : 0.0f; f > 0) {  // cámara de la bala: a negro
        for (int c = 0; c < 3; ++c) out[c] *= 1 - f;
        out[3] = out[3] + (1 - out[3]) * f;
    }
    const bool tinted = std::min({tint[0], tint[1], tint[2]}) < 0.996f;
    if (out[3] < 0.004f && !tinted) return;
    beginFullScreen(app);
    if (tinted) {
        glUniform4f(app.fadeColor, tint[0], tint[1], tint[2], 1);
        glBlendFunc(GL_DST_COLOR, GL_ZERO);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
    if (out[3] >= 0.004f) {
        glUniform4f(app.fadeColor, out[0], out[1], out[2], out[3]);  // color ya multiplicado por lo que tapa
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
    endFullScreen();
}

// Con la bala en vuelo, los bordes de la vista a oscuras: lo que se ve pasar de reojo es lo que marea
void drawTunnel(App& app, const XrFovf& fov) {
    const float strength = app.bulletOn ? app.combat.combat()->bulletView().tunnel : 0;
    if (strength <= 0) return;
    if (!app.tunnelProgram) {
        GLuint vs = compile(GL_VERTEX_SHADER, f3x::Stereo::get().vs("#version 300 es\nuniform vec4 uFov; out vec2 vTan; void main() { vec2 p = vec2("
                                              "float((gl_VertexID & 1) * 4 - 1), float((gl_VertexID & 2) * 2 - 1)); "
                                              "vTan = mix(FOV_OF(uFov).xy, FOV_OF(uFov).zw, p * 0.5 + 0.5); gl_Position = vec4(p, 0.0, 1.0); }").c_str());
        GLuint fs = compile(GL_FRAGMENT_SHADER, "#version 300 es\nprecision mediump float; in vec2 vTan; uniform float uK; out vec4 o; "
                                                "void main() { o = vec4(0.0, 0.0, 0.0, uK * smoothstep(0.5, 0.85, length(vTan))); }");
        app.tunnelProgram = glCreateProgram();
        glAttachShader(app.tunnelProgram, vs);
        glAttachShader(app.tunnelProgram, fs);
        glLinkProgram(app.tunnelProgram);
        app.tunnelFov = glGetUniformLocation(app.tunnelProgram, "uFov"), app.tunnelK = glGetUniformLocation(app.tunnelProgram, "uK");
    }
    beginFullScreen(app);
    glUseProgram(app.tunnelProgram);
    glUniform1f(app.tunnelK, strength);
    glUniform4f(app.tunnelFov, std::tan(fov.angleLeft), std::tan(fov.angleDown), std::tan(fov.angleRight), std::tan(fov.angleUp));
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    endFullScreen();
}

// Brillo del menú Ajustes: multiplica lo ya pintado (de la mitad al doble)
void drawBrightness(App& app) {
    const float gain = app.options.brightnessGain();
    if (std::fabs(gain - 1) < 0.01f) return;
    beginFullScreen(app);
    const float c = gain > 1 ? gain - 1 : gain;
    glUniform4f(app.fadeColor, c, c, c, 1);
    glBlendFunc(GL_DST_COLOR, gain > 1 ? GL_ONE : GL_ZERO);  // destino * (1 + c), o destino * c
    glDrawArrays(GL_TRIANGLES, 0, 3);
    endFullScreen();
}

// Encima de la pose de un personaje: la cabeza hacia quien mire
void turnHead(App& app, const f3::Placement& p, const f3::NifModel& skeleton, std::vector<f3::NifXform>& world) {
    float at[3];
    f3::GameWorld* w = app.game.world();
    app.headLook.apply(p.refId, p.m, skeleton, w && w->lookPoint(p.refId, app.eyeWorld, at) ? at : nullptr, app.animTime, world);
}

// Pose de cada personaje en este instante: una paleta de huesos por forma (se usa en los dos ojos)
// Las de una escena: la celda interior o una tanda de referencias sueltas
void posePalettes(App& app, const EyesView& eyes, const f3::CellScene& scene, const std::vector<std::vector<GpuShape>>& models, bool combat,
                  std::vector<std::vector<std::vector<float>>>& palettes, f3::SceneFx& fx) {
    palettes.resize(scene.placements.size());
    std::vector<f3::NifXform> world, pal;
    std::vector<f3::IdleObject> inHand;  // lo que tiene en la mano por el gesto que hace
    for (size_t pi = 0; pi < scene.placements.size(); ++pi) {
        const f3::Placement& p = scene.placements[pi];
        auto& out = palettes[pi];
        int ri = p.actor && !p.hidden ? scene.modelRig[size_t(p.model)] : -1;
        if (ri < 0) { out.clear(); continue; }
        const bool fighting = combat && app.combat.combat()->isInCombat(p.refId);
        if (!out.empty() && (app.frame + unsigned(pi)) % eyes.poseEvery(p.center, p.radius, app.eyeWorld, fighting)) continue;
        ++app.sessionPerf.posed;
        inHand.clear();
        if (!(combat && app.combat.actorPose(&scene, int(pi), world))) {
            f3::rigWorld(scene.rigs[size_t(ri)], app.animTime + p.animPhase, world);
            if (app.idles.pose(p.refId, scene.rigs[size_t(ri)], app.animTime, p.animPhase, world) && combat)
                app.idles.objects(p.refId, *scene.rigs[size_t(ri)].skeleton, app.animTime, world, inHand);
        }
        turnHead(app, p, *scene.rigs[size_t(ri)].skeleton, world);
        if (combat) app.combat.notePose(&scene, int(pi), world, &inHand);  // su arma va con esta pose
        app.textDepth.addActor(scene, p, world);
        fx.setBones(scene, int(pi), world);
        if (fxgl::relief) app.soft.shadows.pose(scene, int(pi), *scene.rigs[size_t(ri)].skeleton, world);
        const f3::NifModel& m = scene.models[size_t(p.model)];
        out.resize(m.shapes.size());
        for (const GpuShape& g : models[size_t(p.model)]) {
            if (!g.skinned) continue;
            f3::skinPalette(m.shapes[size_t(g.shape)].skin, world, pal);
            std::vector<float>& rows = out[size_t(g.shape)];
            rows.resize(pal.size() * 12);
            for (size_t b = 0; b < pal.size(); ++b)
                for (int i = 0; i < 3; ++i) {
                    float* r = &rows[b * 12 + size_t(i) * 4];
                    for (int c = 0; c < 3; ++c) r[c] = pal[b].s * pal[b].r[i * 3 + c];
                    r[3] = pal[b].t[i];
                }
        }
    }
}

void updatePalettes(App& app, const EyesView& eyes) {
    ++app.frame;
    if (app.exterior.active())
        app.exterior.poseActors(eyes, [&app](uint32_t ref) { return app.systemsUp && app.combat.combat()->isInCombat(ref); });
    // Los que andan cambian de luces: se vuelven a elegir de vez en cuando, unos pocos por fotograma
    auto lights = [&](f3::CellScene& sc) {
        if (sc.lights.empty()) return;
        for (size_t i = app.frame % 16; i < sc.placements.size(); i += 16)
            if (f3::Placement& p = sc.placements[i]; p.actor && !p.hidden) f3::relight(sc, p);
    };
    if (app.ready && app.loaded) {
        lights(app.loaded->scene);
        posePalettes(app, eyes, app.loaded->scene, app.models, app.combatScene, app.palettes, app.fx);
    }
    for (auto& b : app.extras.batches()) {
        lights(b->scene);
        posePalettes(app, eyes, b->scene, b->models, app.systemsUp, b->palettes, b->fx);
    }
}

// Rotación de un cuaternión de OpenXR (espacio STAGE) pasada al mundo del juego, en filas (R(i, j) = r[i*3+j])
void stageRotToWorld(const App& app, const XrQuaternionf& q, float out[9]) {
    float x = q.x, y = q.y, z = q.z, w = q.w;
    // Columnas de la rotación en STAGE
    const float cs[3][3] = {{1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y)},
                            {2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x)},
                            {2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y)}};
    const float yaw = viewPlace(app).yaw, c = std::cos(yaw), sn = std::sin(yaw);
    for (int col = 0; col < 3; ++col) {
        // STAGE (Y arriba, -Z adelante) -> juego (Z arriba, +Y adelante), girado por el jugador
        float ax = cs[col][0], ay = -cs[col][2], az = cs[col][1];
        out[0 * 3 + col] = c * ax - sn * ay;
        out[1 * 3 + col] = sn * ax + c * ay;
        out[2 * 3 + col] = az;
    }
}

// Sube el cuerpo a la GPU (una vez, en cuanto el hilo de carga lo tiene)
void uploadBody(App& app) {
    if (app.bodyUp || !app.bodyLoaded || !app.body) return;
    const f3::PlayerBody& b = *app.body;
    for (const f3::Image& im : app.bodyImages) app.bodyTextures.push_back(makeTexture(im));
    app.bodyImages.clear();
    app.bodyImages.shrink_to_fit();
    for (size_t si = 0; si < b.model.shapes.size(); ++si)
        app.bodyShapes.push_back(makeGpuShape(b.model.shapes[si], int(si), true, b.shapeTexture[si], b.textures));
    for (size_t si = 0; si < b.weapon.shapes.size(); ++si)
        app.weaponShapes.push_back(makeGpuShape(b.weapon.shapes[si], int(si), false, b.weaponTexture[si], b.textures));
    app.bodyUp = true;
}

// Pose del cuerpo en este fotograma: bajo los ojos, con las manos en los mandos. Va después de mover al jugador.
// Pose de OpenXR -> matriz en columnas (espacio STAGE)
void poseMatrix(const XrPosef& p, float m[16]) {
    const XrQuaternionf& q = p.orientation;
    float x = q.x, y = q.y, z = q.z, w = q.w;
    m[0] = 1 - 2 * (y * y + z * z); m[1] = 2 * (x * y + w * z);     m[2] = 2 * (x * z - w * y);     m[3] = 0;
    m[4] = 2 * (x * y - w * z);     m[5] = 1 - 2 * (x * x + z * z); m[6] = 2 * (y * z + w * x);     m[7] = 0;
    m[8] = 2 * (x * z + w * y);     m[9] = 2 * (y * z - w * x);     m[10] = 1 - 2 * (x * x + y * y); m[11] = 0;
    m[12] = p.position.x;           m[13] = p.position.y;           m[14] = p.position.z;           m[15] = 1;
}

// NifXform (mundo del juego) -> matriz en columnas
Mat4 xformMatrix(const f3::NifXform& x) {
    Mat4 m = Mat4::identity();
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) m.m[c * 4 + r] = x.s * x.r[r * 3 + c];
    for (int r = 0; r < 3; ++r) m.m[12 + r] = x.t[r];
    return m;
}

// Panel del Pip-Boy: va con el antebrazo izquierdo del cuerpo; el grip derecho lo agarra y lo recoloca
void updatePipPanel(App& app, bool forearmValid, const Mat4& forearmStage, bool rightValid, const float rightHand[16],
                    float dt) {
    if (forearmValid && app.body && app.body->screenValid) {
        pipboyFit(app.pip, app.body->pipboyPivot, f3::PipboySize::value);
        // Por defecto, en la pantalla del modelo
        pipboySetDefault(app.pip, app.body->screenPanel);
        pipboySetScreen(app.pip, app.body.get(), app.body->screenMesh);
    }
    XrActionStateGetInfo gi{XR_TYPE_ACTION_STATE_GET_INFO};
    gi.action = app.grabAction;
    XrActionStateBoolean g{XR_TYPE_ACTION_STATE_BOOLEAN};
    HandInput::get().boolean(app.session, &gi, &g);
    gi.action = app.turnAction;
    XrActionStateVector2f tv{XR_TYPE_ACTION_STATE_VECTOR2F};
    HandInput::get().stick(app.session, &gi, &tv);
    // Sin mandos, solo con el puño entero: señalando se tienen cerrados los otros tres dedos
    const HandInput& free = HandInput::get();
    const bool grab = g.isActive && g.currentState && (!free.on() || (free.valid(1) && free.shape(1).curl[0] > 0.6f));
    if (pipboyFollow(app.pip, forearmValid, forearmStage.m, rightValid, rightHand, grab,
                     tv.isActive ? tv.currentState.y : 0.0f, dt))
        haptic(app, 0.4f, 40);
}

// El jugador está naciendo (CG00 sin acabar): todavía no tiene un cuerpo que enseñar
bool beingBorn(App& app) {
    f3::GameWorld* w = app.game.active() ? app.game.world() : nullptr;
    const f3::Quest* q = w ? w->questDb().questByEdid("CG00") : nullptr;
    return q && w->quests().running(q->formId) && !w->quests().stageDone(q->formId, 100);
}

uint32_t fnv(uint32_t h, const std::string& s) {
    for (char c : s) h = (h ^ uint8_t(std::tolower(uint8_t(c)))) * 16777619u;
    return h;
}

// Dónde está el jugador, con un número igual en las dos gafas (0: aún en ningún sitio)
uint32_t coopPlace(App& app) {
    if (app.exterior.active()) return app.exterior.worldId();
    if (!app.ready || !app.loaded || !app.esm) return 0;
    if (app.coopCell != app.loaded->scene.cellEditorId) {
        const f3::Record* c = app.esm->byEditorId(app.loaded->scene.cellEditorId);
        app.coopCell = app.loaded->scene.cellEditorId, app.coopCellId = c ? c->formId : 0;
    }
    return app.coopCellId;
}

// Paletas de huesos para la GPU. friendAt: cuál de los amigos, que también llevan la cabeza (-1: el cuerpo propio)
void bodyRows(const App& app, const std::vector<f3::NifXform>& world, int friendAt, std::vector<std::vector<float>>& out) {
    const bool all = friendAt >= 0, his = all && app.friendModel[friendAt].body;
    const f3::PlayerBody& b = his ? *app.friendModel[friendAt].body : *app.body;
    std::vector<f3::NifXform> pal;
    out.resize(b.model.shapes.size());
    for (const GpuShape& g : his ? app.friendModel[friendAt].shapes : app.bodyShapes) {
        if (!g.skinned || !(b.visible[size_t(g.shape)] || (all && b.headShape[size_t(g.shape)]))) continue;
        f3::skinPalette(b.model.shapes[size_t(g.shape)].skin, world, pal);
        std::vector<float>& rows = out[size_t(g.shape)];
        rows.resize(pal.size() * 12);
        for (size_t k = 0; k < pal.size(); ++k)
            for (int i = 0; i < 3; ++i) {
                float* r = &rows[k * 12 + size_t(i) * 4];
                for (int c = 0; c < 3; ++c) r[c] = pal[k].s * pal[k].r[i * 3 + c];
                r[3] = pal[k].t[i];
            }
    }
}

void updateBody(App& app, XrTime now, float headYaw, const XrVector3f& headPos, const XrQuaternionf& headRot, float dt) {
    app.bodyPalette.clear();
    app.coopMine = false;
    // Mano derecha (para agarrar el panel), aunque no haya cuerpo
    float rightHand[16];
    bool rightValid = false;
    {
        XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
        const XrSpaceLocationFlags need = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
        rightValid = app.gripSpace[1] != XR_NULL_HANDLE &&
                     XR_SUCCEEDED(HandInput::get().locate(app.gripSpace[1], app.space, now, &loc)) && (loc.locationFlags & need) == need;
        if (rightValid) poseMatrix(loc.pose, rightHand);
        app.rightHandValid = rightValid;
        if (rightValid) stageToWorld(app, loc.pose.position, app.rightHandPos), stageRotToWorld(app, loc.pose.orientation, app.rightHandRot);  // para agarrar
    }
    for (int h = 0; h < 2; ++h) {  // las dos, también de bebé: cogen los juguetes
        XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
        const XrSpaceLocationFlags need = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
        auto& raw = app.rawHand[h];
        raw.valid = app.gripSpace[h] != XR_NULL_HANDLE && XR_SUCCEEDED(HandInput::get().locate(app.gripSpace[h], app.space, now, &loc)) && (loc.locationFlags & need) == need;
        if (raw.valid) stageToWorld(app, loc.pose.position, raw.pos), stageRotToWorld(app, loc.pose.orientation, raw.rot);
    }
    {
        XrActionStateGetInfo gi{XR_TYPE_ACTION_STATE_GET_INFO};
        gi.action = app.fingerGripAction, gi.subactionPath = app.handPath[0];
        XrActionStateFloat squeeze{XR_TYPE_ACTION_STATE_FLOAT};
        const bool on = app.rawHand[0].valid && XR_SUCCEEDED(HandInput::get().number(app.session, &gi, &squeeze)) && squeeze.isActive;
        app.leftGrip = on && squeeze.currentState > (app.leftGrip ? 0.4f : 0.6f);
    }
    if (!app.bodyUp || !(app.ready || app.exterior.active()) || app.playerScale < 0.9f || beingBorn(app) ||
        (app.cine.on && app.cine.camera.lying)) {
        // Sin cuerpo (tampoco de bebé ni tumbado: el de adulto no cabe bajo unos ojos tan bajos)
        app.bodyPalette.clear();
        stageToWorld(app, headPos, app.pipLampAt), app.pipLampAt[2] -= 35 * app.playerScale;  // la luz, a la altura del pecho
        updatePipPanel(app, false, Mat4::identity(), rightValid, rightHand, dt);
        return;
    }
    const f3::PlayerBody& b = *app.body;
    f3::BodyPoseInput in;
    stageToWorld(app, headPos, in.eye);
    in.headYaw = app.playerYaw + headYaw;
    in.feetZ = app.player[2];
    in.stepLag = app.stepEase.lag();
    in.scale = playerSize(app);
    if (app.sittingDown && b.seat) {
        in.seated = true;
        std::memcpy(in.seatPos, app.cine.pos, sizeof(in.seatPos));
        in.seatYaw = -app.cine.yaw;
    } else if (app.vertibird.craft.aboard && b.seat) {
        in.seated = true;
        app.vertibird.craft.toWorld(f3::kVertibirdSeats[app.vertibird.seat].floor, in.seatPos);
        in.seatYaw = app.vertibird.craft.yaw + f3::kVertibirdSeats[app.vertibird.seat].turn;
    }
    in.air = (app.jetpack || app.options.rescueFlight) && app.fly.flying && !app.sittingDown && !app.cine.on;  // las piernas cuelgan
    // En el aire o nadando no hay suelo que buscar; si no, cada pie en el suyo
    if (app.onGround && !app.swim.swimming)
        in.ground = [&app](float x, float y, float top, float bottom, float& z) {
            if (app.exterior.active()) return app.exterior.groundHeight(x, y, top, bottom, z);
            return app.ready && app.loaded && app.loaded->collision.groundHeight(x, y, top, bottom, z);
        };
    const XrSpaceLocationFlags need = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    for (int h = 0; h < 2; ++h) {
        XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
        in.hand[h] = app.gripSpace[h] != XR_NULL_HANDLE &&
                     XR_SUCCEEDED(HandInput::get().locate(app.gripSpace[h], app.space, now, &loc)) && (loc.locationFlags & need) == need;
        if (!in.hand[h]) continue;
        stageToWorld(app, loc.pose.position, in.handPos[h]);
        stageRotToWorld(app, loc.pose.orientation, in.handRot[h]);
        // Dedos
        XrActionStateGetInfo fi{XR_TYPE_ACTION_STATE_GET_INFO};
        fi.subactionPath = app.handPath[h];
        XrActionStateFloat fv{XR_TYPE_ACTION_STATE_FLOAT};
        XrActionStateBoolean bv{XR_TYPE_ACTION_STATE_BOOLEAN};
        fi.action = app.fingerIndexAction;
        float trigger = XR_SUCCEEDED(HandInput::get().number(app.session, &fi, &fv)) && fv.isActive ? fv.currentState : 0.0f;
        fi.action = app.fingerIndexTouchAction;
        bool triggerTouch = XR_SUCCEEDED(HandInput::get().boolean(app.session, &fi, &bv)) && bv.isActive && bv.currentState;
        fv = {XR_TYPE_ACTION_STATE_FLOAT};
        fi.action = app.fingerGripAction;
        float squeeze = XR_SUCCEEDED(HandInput::get().number(app.session, &fi, &fv)) && fv.isActive ? fv.currentState : 0.0f;
        bv = {XR_TYPE_ACTION_STATE_BOOLEAN};
        fi.action = app.fingerThumbAction;
        bool thumbTouch = XR_SUCCEEDED(HandInput::get().boolean(app.session, &fi, &bv)) && bv.isActive && bv.currentState;
        // Índice: estirado si no toca el gatillo (señalar), apoyado si lo toca y cerrándose al apretarlo
        in.index[h] = triggerTouch || trigger > 0.05f ? 0.35f + 0.65f * trigger : 0.0f;
        in.grip[h] = 0.15f + 0.85f * (app.fistShut[h] ? std::max(squeeze, trigger) : squeeze);
        in.thumb[h] = thumbTouch ? 1.0f : 0.0f;
        if (const HandInput& free = HandInput::get(); free.valid(h)) {
            // Sin mandos: cada dedo como el suyo, también en las gafas de un amigo. Las de antes de la 3.2 solo entienden el índice, los
            // otros tres juntos y el pulgar
            const f3::HandShape& s = free.shape(h);
            in.real[h] = true;
            std::memcpy(in.realDir[h], s.dir, sizeof(in.realDir[h]));
            std::memcpy(in.realHinge[h], s.hinge, sizeof(in.realHinge[h]));
            in.index[h] = s.curl[0], in.grip[h] = 0.15f + 0.85f * (s.curl[1] + s.curl[2] + s.curl[3]) / 3, in.thumb[h] = s.curl[4];
        }
    }
    if (in.hand[1] && app.aimSpace != XR_NULL_HANDLE) {
        XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
        if (XR_SUCCEEDED(HandInput::get().locate(app.aimSpace, app.gripSpace[1], now, &loc)) && (loc.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT)) {
            const XrQuaternionf& q = loc.pose.orientation;
            const float forward[3] = {-2 * (q.x * q.z + q.w * q.y), -2 * (q.y * q.z - q.w * q.x), -(1 - 2 * (q.x * q.x + q.y * q.y))};
            if (app.handAim.update(forward))
                LOGI("puntería: el mando derecho apunta %.1f grados por debajo de su agarre y %.1f hacia la izquierda",
                     app.handAim.downDeg(), app.handAim.leftDeg());
        }
    }
    std::memcpy(in.aim, app.handAim.dir, sizeof(in.aim));
    // Sin mando no hay ángulo de mando que corregir: el cañón va recto con la mano, de la muñeca a los nudillos (HandShape::rot)
    if (HandInput::get().valid(1)) in.aim[0] = 0, in.aim[1] = -std::sin(0.6f), in.aim[2] = -std::cos(0.6f);
    in.stim = app.hands.stimHand();
    // En la partida, solo con un arma equipada (de niño no hay); sin partida, la de 10 mm como siempre
    // (y con su modelo ya leído: hasta entonces la mano lleva el del arma de antes)
    in.weaponDrawn = b.hasWeapon() && (!app.game.active() || (app.equippedWeapon != 0 && app.weaponModel == app.equippedWeapon));
    if (app.systemsUp) in.weaponKick = app.combat.recoil(), in.weaponReload = app.combat.reloadProgress();
    if (app.hands.twoHanded() && in.hand[0] && in.hand[1]) {
        app.hands.steady(dt, in.handPos[1], in.handRot[1], in.handPos[0], in.handRot[0]);
        in.weaponKick *= 0.5f;  // sujeta con las dos, salta menos
    }
    in.vel[0] = app.moveVel[0];
    in.vel[1] = app.moveVel[1];
    in.run = app.gait.runBlend();
    in.dt = dt;
    if (app.coop.active() || app.help.visit().busy()) {
        float r[9];
        stageRotToWorld(app, headRot, r);
        app.coopPose = f3::friendPoseOf(in, r, coopPlace(app), app.onGround);
        // El Vertibird: el anfitrión dice siempre dónde está; un invitado, solo sentado en él
        if (const VertibirdView& v = app.vertibird; v.craft.here && v.world == app.coopPose.place && (v.craft.aboard || !visiting(app))) {
            f3net::Ride& q = app.coopPose.ride;
            q.on = true, q.flying = v.craft.flying, q.yaw = v.craft.yaw, q.power = v.craft.power, q.tilt = v.craft.tilt;
            q.seat = !v.craft.aboard ? f3net::Ride::kNone : v.seat ? f3net::Ride::kPassenger : f3net::Ride::kPilot;
            std::memcpy(q.pos, v.craft.pos, sizeof q.pos);
            if (v.craft.aboard && v.seat >= 2) f3::moveSeat(app.coopPose, v.craft, v.seat, 1);
        }
        radioPlace(app);
        app.coopPose.radio = app.radio.desk.tuned();
        app.coopMine = true;
    }
    std::vector<f3::NifXform> world;
    f3::posePlayerBody(b, app.bodyState, in, app.animTime, world);
    app.weaponShown = in.weaponDrawn && in.hand[1];
    if (app.weaponShown) app.weaponWorld = world[size_t(b.weaponBone)];
    for (int h = 0; h < 2; ++h)
        std::memcpy(app.elbowAt[h], world[size_t(b.fore[h])].t, sizeof(app.elbowAt[h])), std::memcpy(app.wristAt[h], world[size_t(b.hand[h])].t, sizeof(app.wristAt[h])),
            app.handBone[h] = world[size_t(b.hand[h])];
    {
        float r[9];
        stageRotToWorld(app, headRot, r);
        f3::VrHands::levelHead(in.eye, r, app.bodyState.yaw, in.scale, app.headLevel);
    }
    {
        const f3::NifXform& fore = world[size_t(b.fore[0])];
        const float* p = b.pipboyPivot;
        for (int r = 0; r < 3; ++r) app.pipLampAt[r] = fore.t[r] + fore.s * (fore.r[r * 3] * p[0] + fore.r[r * 3 + 1] * p[1] + fore.r[r * 3 + 2] * p[2]);
    }
    updatePipPanel(app, true, worldToStage(app) * xformMatrix(world[size_t(b.fore[0])]), rightValid, rightHand, dt);
    bodyRows(app, world, -1, app.bodyPalette);
}

// Lo que no es de ninguna escena (cuerpos de los jugadores, armas de los personajes) con la luz de donde está
void beginLit(App& app, const f3::CellScene& light, const Mat4& vp, const float eye[3]) {
    glEnable(GL_DEPTH_TEST);
    glFrontFace(GL_CCW);
    glCullFace(GL_BACK);
    glUseProgram(app.program);
    glUniform1i(app.uTex, 0);
    glUniform1i(app.uGlow, 1);
    glActiveTexture(GL_TEXTURE0);
    app.mirrorUniforms.begin();
    const Mat4 id = Mat4::identity();
    glUniformMatrix4fv(app.uMvp, 1, GL_FALSE, vp.m);
    glUniformMatrix4fv(app.uModel, 1, GL_FALSE, id.m);
    glUniform3fv(app.uAmbient, 1, light.ambientG);
    glUniform3fv(app.uDirColor, 1, light.directionalG);
    glUniform3fv(app.uDirVec, 1, light.directionalDir);
    glUniform3fv(app.uEye, 1, eye);
    glUniform3fv(app.uFogColor, 1, light.fogColor);
    glUniform3f(app.uFog, light.fogNear, light.fogFar, light.fogPower);
    setImageSpace(app);
}

// Las ocho luces más fuertes de from (si la hay) que llegan a algo, y los fogonazos
void lightsNear(App& app, const f3::CellScene* from, const float at[3], float radius, float flashRadius) {
    float lpos[8 * 3], lcol[8 * 3], lrad[8];
    int nl = 0;
    if (from) {
        app.nearLights.clear();
        for (size_t i = 0; i < from->lights.size(); ++i) {
            const f3::PointLight& L = from->lights[i];
            float d2 = 0;
            for (int k = 0; k < 3; ++k) d2 += (L.pos[k] - at[k]) * (L.pos[k] - at[k]);
            if (d2 >= (L.radius + radius) * (L.radius + radius)) continue;
            app.nearLights.push_back({-(L.color[0] + L.color[1] + L.color[2]) * std::max(1.0f - d2 / (L.radius * L.radius), 0.01f), i});
        }
        std::sort(app.nearLights.begin(), app.nearLights.end());
        for (const auto& [neg, i] : app.nearLights) {
            if (nl >= 8) break;
            const f3::PointLight& L = from->lights[i];
            std::memcpy(&lpos[nl * 3], L.pos, 12);
            const float level = f3::lightLevel(L, app.fxTime);
            for (int k = 0; k < 3; ++k) lcol[nl * 3 + k] = L.colorG[k] * level;
            lrad[nl] = L.radius;
            ++nl;
        }
    }
    if (const f3::BurstFx* b = app.bursts.bursts()) nl = addFlashes(b->lights(), at, flashRadius, nl, lpos, lcol, lrad);
    glUniform1i(app.uLightCount, nl);
    if (nl > 0) {
        glUniform3fv(app.uLightPos, nl, lpos);
        glUniform3fv(app.uLightColor, nl, lcol);
        glUniform1fv(app.uLightRadius, nl, lrad);
    }
}

// Las armas que llevan los personajes (en la mano o en la funda), las del cuerpo del jugador, granadas, casquillos...
void drawHeld(App& app, const Mat4& vp, const float eye[3]) {
    if (!app.systemsUp) return;
    const f3::CellScene* light = app.exterior.active() ? &app.exterior.lighting() : app.ready && app.loaded ? &app.loaded->scene : nullptr;
    if (!light) return;
    const std::vector<CombatVr::HeldThing>& things = app.combat.heldThings();
    if (things.empty()) return;
    beginLit(app, *light, vp, eye);
    setLamp(app);
    const f3x::EyesFrustum fr = f3x::Stereo::get().frustum(vp.m);
    app.spotUniforms.begin(*light, fr, app.fxTime);
    glUniform1i(app.uSkinned, 0);
    glUniform1f(app.uAlphaTop, 0);
    f3x::SpaceWarp& warp = f3x::SpaceWarp::get();
    for (int pass = 0; pass < 2; ++pass) {
        if (pass == 1) glEnable(GL_BLEND);
        else glDisable(GL_BLEND);
        glDepthMask(pass == 0 ? GL_TRUE : GL_FALSE);
        for (const CombatVr::HeldThing& t : things) {
            if (!fr.sphere(t.center, t.radius)) continue;
            if (std::none_of(t.shapes->begin(), t.shapes->end(), [&](const GpuShape& g) { return g.blend == (pass == 1); })) continue;
            const Mat4 model = fromArray(t.m), mvp = vp * model;
            glUniformMatrix4fv(app.uMvp, 1, GL_FALSE, mvp.m);
            glUniformMatrix4fv(app.uModel, 1, GL_FALSE, model.m);
            lightsNear(app, t.scene ? t.scene : light, t.center, t.radius, t.radius);
            app.lampUniforms.at(t.center, t.radius);
            app.spotUniforms.at(t.center, t.radius);
            app.magicUniforms.set(t.owner);
            const auto turns = glassTurns(*t.shapes, model.m, eye);
            for (size_t turn = 0; turn < t.shapes->size(); ++turn) {
                const GpuShape& g = (*t.shapes)[pass == 1 && !turns.empty() ? turns[turn] : turn];
                if (g.blend != (pass == 1)) continue;
                const GLuint tex = g.texture >= 0 ? (*t.textures)[size_t(g.texture)] : 0;
                glDepthMask(pass == 0 || g.cut ? GL_TRUE : GL_FALSE);
                if ((pass == 0 || g.cut) && warp.recording())
                    warp.addWorld(f3x::warpKey(t.model, t.place, g.shape), g.vao, g.count, t.m, nullptr, g.doubleSided, nullptr, tex, g.alphaRef);
                app.fxUniforms.set(g.fx, nullptr);
                glUniform1i(app.uHasTex, tex ? 1 : 0);
                glUniform1i(app.uUnlit, g.unlit ? 1 : 0);
                glUniform1f(app.uAlphaRef, g.alphaRef);
                glUniform1f(app.uMatAlpha, g.matAlpha);
                glUniform3fv(app.uEmissive, 1, emissiveScaled(app, g.emissive).data());
                useMaps(app, g, *t.textures);
                if (g.doubleSided && !g.glass) glDisable(GL_CULL_FACE);
                else glEnable(GL_CULL_FACE);
                if (pass == 1) glBlendFunc(g.src, g.dst);
                glUniform1i(app.uAdditive, fxgl::blendKind(g.blend, g.dst));
                glBindTexture(GL_TEXTURE_2D, tex);
                glBindVertexArray(g.vao);
                fxgl::drawGlass(g.count, g.glass, g.parts, t.m, eye);
            }
        }
    }
    app.magicUniforms.none();
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glEnable(GL_CULL_FACE);
    glBindVertexArray(0);
}

// Pinta el cuerpo con el programa del mundo. vp: la misma vista-proyección que el mundo (comparten profundidad).
// palette: la de cada pieza (bodyRows). chest: por dónde se miran las luces. friendAt: cuál de los amigos, con cabeza, o -1. weapon: el nodo
// del arma, o nullptr si no la lleva en la mano.
void drawBodyMesh(App& app, const Mat4& vp, const float eye[3], const std::vector<std::vector<float>>& palette, const float chest[3],
                  int friendAt, const f3::NifXform* weapon) {
    if (palette.empty()) return;
    const f3::CellScene* light = nullptr;
    if (app.exterior.active()) light = friendAt < 0 ? &app.exterior.lighting() : &app.exterior.lighting(uint32_t(friendAt) + 1, reinterpret_cast<const float(*)[3]>(chest), 1);
    else if (app.ready && app.loaded) light = &app.loaded->scene;
    if (!light) return;
    const Mat4 id = Mat4::identity();  // la paleta ya lleva al mundo del juego
    beginLit(app, *light, vp, eye);
    // Dentro: las luces de la celda más fuertes que llegan al pecho
    lightsNear(app, !app.exterior.active() && app.ready && app.loaded ? &app.loaded->scene : nullptr, chest, 0, 60);
    setLamp(app);
    app.lampUniforms.at(chest, 90);
    app.spotUniforms.begin(*light, f3x::Stereo::get().frustum(vp.m), app.fxTime);  // fuera no hay
    app.spotUniforms.at(chest, 60);
    const bool other = friendAt >= 0;
    const App::FriendModel* his = other && app.friendModel[friendAt].body ? &app.friendModel[friendAt] : nullptr;  // con lo que lleva él
    const f3::PlayerBody& b = his ? *his->body : *app.body;
    const std::vector<GpuShape>&shapes = his ? his->shapes : app.bodyShapes, &gunShapes = his ? his->weaponShapes : app.weaponShapes;
    const std::vector<GLuint>& textures = his ? his->textures : app.bodyTextures;
    f3x::SpaceWarp& warp = f3x::SpaceWarp::get();
    for (int pass = 0; pass < 2; ++pass) {
        if (pass == 1) {
            glEnable(GL_BLEND);
            glDepthMask(GL_FALSE);
        }
        for (const GpuShape& g : shapes) {
            if (g.blend != (pass == 1) || !g.skinned || !(b.visible[size_t(g.shape)] || (other && b.headShape[size_t(g.shape)]))) continue;
            if (!other && app.pip.open && b.glow[size_t(g.shape)]) continue;  // el brillo taparía el menú
            const std::vector<float>& rows = palette[size_t(g.shape)];
            if (rows.empty()) continue;
            glUniform1i(app.uSkinned, 1);
            f3x::BoneBuffer::get().set(rows);
            GLuint tex = g.texture >= 0 ? textures[size_t(g.texture)] : 0;
            glDepthMask(pass == 0 || g.cut ? GL_TRUE : GL_FALSE);
            if (pass == 0 || g.cut) warp.addWorld(f3x::warpKey(&palette, 0, g.shape), g.vao, g.count, id.m, &rows, g.doubleSided, nullptr, tex, g.alphaRef, !other);
            glUniform1i(app.uHasTex, tex ? 1 : 0);
            glUniform1i(app.uUnlit, g.unlit ? 1 : 0);
            glUniform1f(app.uAlphaRef, g.alphaRef);
            glUniform1f(app.uMatAlpha, g.matAlpha);
            glUniform3fv(app.uEmissive, 1, emissiveScaled(app, g.emissive).data());
            useMaps(app, g, textures);
            if (g.doubleSided) glDisable(GL_CULL_FACE);
            else glEnable(GL_CULL_FACE);
            if (pass == 1) glBlendFunc(g.src, g.dst);
            glUniform1i(app.uAdditive, g.blend && g.dst == GL_ONE ? 1 : 0);
            glBindTexture(GL_TEXTURE_2D, tex);
            glBindVertexArray(g.vao);
            glDrawElements(GL_TRIANGLES, g.count, GL_UNSIGNED_SHORT, nullptr);
        }
        // Arma: rígida, con la matriz del nodo Weapon
        if (weapon && !gunShapes.empty()) {
            Mat4 model = xformMatrix(*weapon);
            Mat4 mvp = vp * model;
            glUniformMatrix4fv(app.uMvp, 1, GL_FALSE, mvp.m);
            glUniformMatrix4fv(app.uModel, 1, GL_FALSE, model.m);
            glUniform1i(app.uSkinned, 0);
            for (const GpuShape& g : gunShapes) {
                if (g.blend != (pass == 1)) continue;
                GLuint tex = g.texture >= 0 ? textures[size_t(g.texture)] : 0;
                glDepthMask(pass == 0 || g.cut ? GL_TRUE : GL_FALSE);
                if (pass == 0 || g.cut) warp.addWorld(f3x::warpKey(&palette, 1, g.shape), g.vao, g.count, model.m, nullptr, g.doubleSided, nullptr, tex, g.alphaRef, !other);
                glUniform1i(app.uHasTex, tex ? 1 : 0);
                glUniform1i(app.uUnlit, g.unlit ? 1 : 0);
                glUniform1f(app.uAlphaRef, g.alphaRef);
                glUniform1f(app.uMatAlpha, g.matAlpha);
                glUniform3fv(app.uEmissive, 1, emissiveScaled(app, g.emissive).data());
                useMaps(app, g, textures);
                if (g.doubleSided) glDisable(GL_CULL_FACE);
                else glEnable(GL_CULL_FACE);
                if (pass == 1) glBlendFunc(g.src, g.dst);
                glUniform1i(app.uAdditive, g.blend && g.dst == GL_ONE ? 1 : 0);
                glBindTexture(GL_TEXTURE_2D, tex);
                glBindVertexArray(g.vao);
                glDrawElements(GL_TRIANGLES, g.count, GL_UNSIGNED_SHORT, nullptr);
            }
            glUniformMatrix4fv(app.uMvp, 1, GL_FALSE, vp.m);
            glUniformMatrix4fv(app.uModel, 1, GL_FALSE, id.m);
        }
    }
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glBindVertexArray(0);
}

void drawBody(App& app, const Mat4& vp, const float eye[3]) {
    const float chest[3] = {eye[0], eye[1], eye[2] - 40.0f};
    drawBodyMesh(app, vp, eye, app.bodyPalette, chest, -1, app.weaponShown ? &app.weaponWorld : nullptr);
}

// ---------------------------------------------------------------- cooperativo: el otro jugador (android/remote_player)
void drawFriends(App& app, const Mat4& vp, const float eye[3]) {
    for (int i = 0; i < App::kFriends; ++i) {
        const FriendBody& f = app.friendBody[i];
        if (!f.shown()) continue;
        const float chest[3] = {f.eye()[0], f.eye()[1], f.eye()[2] - 40.0f};
        if (!Frustum(vp.m).sphere(chest, 140)) continue;
        const f3::PlayerBody& b = app.friendModel[i].body ? *app.friendModel[i].body : *app.body;
        drawBodyMesh(app, vp, eye, app.coopPalette[i], chest, i, f.armed() ? &f.bones()[size_t(b.weaponBone)] : nullptr);
    }
}

// La insignia de Port Dev, encima de su cabeza y de cara a quien mira. Solo si lo ha dicho el servidor
void drawBadge(App& app, const Mat4& vp, const float eye[3], int friendAt) {
    if (!app.friendBody[friendAt].shown() || !app.help.friendIsDev(friendAt)) return;
    constexpr int kW = 128, kH = 32;
    vrtext::Panel& p = app.badge;
    if (!p.program) {
        vrtext::Canvas c;
        c.resize(kW, kH);
        const uint8_t paper[4] = {0, 0, 0, 150}, ink[4] = {255, 182, 66, 255};
        c.fill(0, 0, kW, kH, paper);
        c.text((kW - 8 * 12) / 2, 9, "PORT DEV", ink);
        p.init(kW, kH);
        p.upload(c);
    }
    const float* head = app.friendBody[friendAt].eye();
    const float at[3] = {head[0], head[1], head[2] + 26};
    float n[2] = {eye[0] - at[0], eye[1] - at[1]};
    const float l = std::hypot(n[0], n[1]);
    if (l < 1) return;
    n[0] /= l, n[1] /= l;
    const float w = std::clamp(l * 0.09f, 36.0f, 160.0f), h = w * kH / kW;  // de lejos crece, para que se lea
    const float x[3] = {-n[1] * w, n[0] * w, 0}, y[3] = {0, 0, h}, o[3] = {at[0], at[1], at[2] + h / 2};
    float m[16];
    for (int r = 0; r < 4; ++r) {
        m[r] = vp.m[r] * x[0] + vp.m[4 + r] * x[1];
        m[4 + r] = vp.m[8 + r] * y[2];
        m[8 + r] = vp.m[r] * n[0] + vp.m[4 + r] * n[1];
        m[12 + r] = vp.m[r] * o[0] + vp.m[4 + r] * o[1] + vp.m[8 + r] * o[2] + vp.m[12 + r];
    }
    p.draw(m);
}

// El láser de depuración: un prisma fino y rojo, del mando a lo que toca, y lo señalado sumando rojo (lo de fuera lo resalta
// ExteriorView). En la foto de una marca, sin resaltar: se tiene que ver como es
void drawLaser(App& app, const Mat4& vp, const float eye[3]) {
    App::Laser& z = app.laser;
    if (!z.on) return;
    const f3::CellScene* light = app.exterior.active() ? &app.exterior.lighting() : app.ready && app.loaded ? &app.loaded->scene : nullptr;
    if (!light) return;
    float up[3] = {0, 0, 1};
    if (std::fabs(z.dir[2]) > 0.9f) up[0] = 1, up[2] = 0;
    const float* d = z.dir;
    float u[3] = {d[1] * up[2] - d[2] * up[1], d[2] * up[0] - d[0] * up[2], d[0] * up[1] - d[1] * up[0]};
    const float ul = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
    for (float& x : u) x /= ul;
    const float v[3] = {d[1] * u[2] - d[2] * u[1], d[2] * u[0] - d[0] * u[2], d[0] * u[1] - d[1] * u[0]};
    const float r = 0.5f, start = 8, end = std::max(z.pick.dist, start + 1);  // ~7 mm de grueso; empieza por delante del mando
    float line[18 * 3];
    int n = 0;
    const auto put = [&](int k, float t) {
        const float a = float(k % 3) * 2.0943951f;
        for (int i = 0; i < 3; ++i) line[n * 3 + i] = z.from[i] + d[i] * t + (std::cos(a) * u[i] + std::sin(a) * v[i]) * r;
        ++n;
    };
    for (int k = 0; k < 3; ++k) put(k, start), put(k + 1, start), put(k + 1, end), put(k, start), put(k + 1, end), put(k, end);

    beginLit(app, *light, vp, eye);
    app.fxUniforms.reset();
    glUniform1i(app.uSkinned, 0);
    glUniform1i(app.uHasTex, 0);
    glUniform1i(app.uHasGlow, 0);
    if (app.uHasRelief >= 0) glUniform1i(app.uHasRelief, 0);
    glUniform1f(app.uAlphaRef, -1);
    glUniform1f(app.uAlphaTop, 0);
    glUniform1f(app.uMatAlpha, 1);
    glUniform1i(app.uLightCount, 0);
    glUniform1i(app.uAdditive, 0);
    glUniform1i(app.uUnlit, 1);
    if (!z.vao) {
        glGenVertexArrays(1, &z.vao);
        glGenBuffers(1, &z.vbo);
        glBindVertexArray(z.vao);
        glBindBuffer(GL_ARRAY_BUFFER, z.vbo);
        glBufferData(GL_ARRAY_BUFFER, sizeof line, nullptr, GL_DYNAMIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 12, nullptr);
    }
    glBindVertexArray(z.vao);
    glBindBuffer(GL_ARRAY_BUFFER, z.vbo);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof line, line);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glVertexAttrib3f(1, 0, 0, 1);  // sin lista: el mismo para todos los vértices
    glVertexAttrib2f(2, 0, 0);
    glVertexAttrib4f(3, 1, 0.1f, 0.1f, 1);
    glDisable(GL_CULL_FACE);
    glDrawArrays(GL_TRIANGLES, 0, n);
    glVertexAttrib4f(3, 1, 1, 1, 1);

    const f3::CellScene* scene = nullptr;
    const std::vector<std::vector<GpuShape>>* models = nullptr;
    const std::vector<std::vector<std::vector<float>>>* palettes = nullptr;
    const f3::DoorAnimator* doors = nullptr;
    const f3::SceneFx* fx = nullptr;
    if (z.where == App::Laser::kRoom && app.ready && app.loaded) scene = &app.loaded->scene, models = &app.models, palettes = &app.palettes, doors = &app.doorAnim, fx = &app.fx;
    else if (z.where == App::Laser::kExtra)
        if (const auto* b = laserBatch(app)) scene = &b->scene, models = &b->models, palettes = &b->palettes, doors = &b->anim, fx = &b->fx;
    const size_t at = size_t(z.pick.placement);
    if (app.markPhotos.empty() && scene && z.pick.placement >= 0 && at < scene->placements.size() && size_t(scene->placements[at].model) < models->size()) {
        const f3::Placement& p = scene->placements[at];
        const Mat4 place = fromArray(p.m);
        const auto* pieces = doors->shapeDeltas(int(at));
        const auto* states = fx->shapes(int(at));
        const float black[3] = {0, 0, 0}, red[3] = {0.9f, 0.2f, 0};
        glUniform3fv(app.uAmbient, 1, black);
        glUniform3fv(app.uDirColor, 1, black);
        glUniform3fv(app.uEmissive, 1, red);
        glUniform1i(app.uUnlit, 0);
        glUniform1i(app.uAdditive, 1);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        glDepthMask(GL_FALSE);
        glDepthFunc(GL_LEQUAL);
        for (const GpuShape& g : (*models)[size_t(p.model)]) {
            const size_t si = size_t(g.shape);
            const f3::FxShapeState* st = states && si < states->size() ? &(*states)[si] : nullptr;
            if (st && st->hidden) continue;
            const f3::NifXform* delta = pieces && si < pieces->size() ? &(*pieces)[si] : st && st->moved ? &st->delta : nullptr;
            const Mat4 model = delta ? place * xformMatrix(*delta) : place, mvp = vp * model;
            const std::vector<float>* rows = g.skinned && at < palettes->size() && si < (*palettes)[at].size() ? &(*palettes)[at][si] : nullptr;
            if (rows && rows->empty()) rows = nullptr;
            glUniform1i(app.uSkinned, rows ? 1 : 0);
            if (rows) f3x::BoneBuffer::get().set(*rows);
            glUniformMatrix4fv(app.uMvp, 1, GL_FALSE, mvp.m);
            glUniformMatrix4fv(app.uModel, 1, GL_FALSE, model.m);
            glBindVertexArray(g.vao);
            glDrawElements(GL_TRIANGLES, g.count, GL_UNSIGNED_SHORT, nullptr);
        }
        glUniform1i(app.uSkinned, 0);
        glDepthFunc(GL_LESS);
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }
    glUniform1i(app.uAdditive, 0);
    glEnable(GL_CULL_FACE);
    glBindVertexArray(0);
}

// Huella de los datos: qué plugins hay, en qué orden y con cuántos registros. Sin leer los ficheros enteros
uint32_t dataPrint(const f3::EsmFile& esm) {
    uint32_t data = fnv(2166136261u, std::to_string(esm.records().size()));
    for (const std::string& p : esm.plugins()) data = fnv(data, p);
    return data ? data : 1;
}

// Al lado del otro jugador, que está en este mismo sitio
void goBeside(App& app, const f3net::Pose& h) {
    if (!app.exterior.active() && !(app.ready && app.loaded)) return;
    const float from[3] = {h.eye[0], h.eye[1], h.feetZ};
    float to[3] = {from[0], from[1], from[2]};  // si no cabe en ningún lado, con él
    f3::stepAside([&app](float* p, float x, float y, float& vz, float t) {
        return app.exterior.active() ? app.exterior.move(p, x, y, vz, t) : app.loaded->collision.move(p, x, y, vz, t);
    }, from, to);
    std::memcpy(app.player, to, sizeof(app.player));
    app.velZ = 0;
    app.headToPlayer = true;
}

// Balizas de ayuda (world/help_signal) y viajes a la partida del amigo (world/friend_visit)
void initHelp(App& app) {
    f3net::Beacons::Config c;
    c.data = dataPrint(*app.esm);
    c.address = javaString(app, "getCoopAddress");
    app.help.setup(c, F3_VERSION);
    if (const char* p = app.android->activity->internalDataPath) app.help.remember(std::string(p) + "/cooperativo.txt");
    if (*F3_RELAY) app.help.online(makeRelayPipe(app.env, app.android->activity->clazz), F3_RELAY, f3net::makeDatagrams(), makeRelayPipe(app.env, app.android->activity->clazz), f3net::kStunHost, makeRelayPipe(app.env, app.android->activity->clazz),
                                   {makeRelayPipe(app.env, app.android->activity->clazz), f3net::makeDatagrams()}, {makeRelayPipe(app.env, app.android->activity->clazz), f3net::makeDatagrams()});
    app.help.askCode = [&app](std::function<void(const std::string&)> done) {
        app.game.askCode([done](const std::string& code) { if (!code.empty()) done(code); });
    };
    app.help.askMeta = [&app](const std::string& now, std::function<void(const std::string&)> done) {
        app.game.askMeta(now, [done](const std::string& name) { if (!name.empty()) done(name); });
    };
    // Chat de voz: el permiso se pide la primera vez que hace falta
    app.help.microphone = [&app, allowed = false, asked = false, lookAt = 0.0](bool want) mutable {
        using M = f3::HelpSignal::Mic;
        if (want && !allowed) {
            const double now = steadySeconds();
            if (!asked) asked = true, lookAt = now + 0.5, (allowed = javaBool(app, "micAllowed")) || javaBool(app, "askMic");
            else if (now >= lookAt) lookAt = now + 0.5, allowed = javaBool(app, "micAllowed");
            if (!allowed) return javaBool(app, "micDenied") ? M::kDenied : M::kAsking;
        }
        if (!want) asked = false;
        const f3a::Mic m = f3a::mic(want);
        return m == f3a::Mic::kOn ? M::kOn : m == f3a::Mic::kFailed ? M::kFailed : m == f3a::Mic::kOff ? M::kOff : M::kAsking;
    };
    app.help.hearMic = f3a::micRead;
    app.help.attach(*app.character);
    // Live Report: lo que recibe Port Dev de la partida del jugador, y lo que apunta con sus marcas
    app.help.about = [&app] { return std::string("F3Quest ") + F3_VERSION + " " + F3_COMMIT + ", " + modeName(app); };
    app.help.logTail = [] { return f3::SessionLog::get().tail(f3net::kMaxDebugText * f3net::kMaxLogParts); };
    app.help.marked = [&app](int mark, const std::string& text) { app.marks.there(mark, text); };
    app.help.playerLog = [&app](const std::string&, const std::string& about, const std::string& log) {
        const std::string file = "player_" + std::to_string(++app.playerLogs) + ".txt";
        LOGI("Live Report: %s, de %s", file.c_str(), about.c_str());
        if (!app.marks.keep(file, about + "\n" + log)) LOGE("Live Report: no se puede guardar el registro del jugador");
    };
    if (app.marks.dev()) app.help.portDev(app.marks.key());
    app.help.devChanged = [&app](bool on) { devModeChanged(app, on); };
    app.help.log = [](const std::string& s) { LOGI("%s", s.c_str()); };
    app.help.tell = [&app](const std::string& s) { app.game.notify(s); };
    app.help.changed = [&app] { if (app.character) app.character->menus().friendsChanged(); };
    f3::FriendVisit& v = app.help.visit();
    v.keep = [&app](const std::vector<uint8_t>& mine) { app.game.saveAlone(mine); };
    v.loaded = [&app] { app.raceMenu.drop(), app.game.worldChanged(); };
    // El personaje del online, en su propio sitio: no sale en la lista de partidas
    if (const char* p = app.android->activity->internalDataPath) {
        const f3::SaveStore store(std::string(p) + "/online");
        store.read("personaje", app.hero);
        LOGI("personaje del online: %s", app.hero.empty() ? "aún no hay" : std::to_string(app.hero.size()).c_str());
        v.keepHero = [&app, store](const std::vector<uint8_t>& hero) {
            app.hero = hero;
            if (app.heroWrite.valid()) app.heroWrite.wait();
            app.heroWrite = std::async(std::launch::async, [store, hero] {
                std::string err;
                if (!store.write("personaje", hero, &err)) LOGE("personaje del online: %s", err.c_str());
            });
        };
    }
    v.hero = [&app] { return app.hero; };
    v.beside = [&app](const f3net::Pose& host) { goBeside(app, host); };
    v.takeAboard = [&app](const f3net::Pose&) {
        if (app.vertibird.craft.aboard) return true;
        if (!app.game.active() || app.sittingDown || app.cine.on || !followHost(app, 0)) return false;
        app.headToPlayer = false;
        boardVertibird(app);
        return true;
    };
}

// Se está cargando un sitio
bool placeLoading(App& app) {
    return app.move.wanted || !app.loadDone || (app.exterior.active() ? !app.exterior.ready(app.player) && !app.vertibird.craft.aboard  // volando, lo de abajo puede ir llegando
                                                                      : app.loaded && !app.ready && app.loaded->error.empty());
}

void dropShapes(std::vector<GpuShape>& shapes) {
    for (GpuShape& g : shapes) {
        glDeleteVertexArrays(1, &g.vao);
        glDeleteBuffers(1, &g.vbo);
        glDeleteBuffers(1, &g.ibo);
    }
    shapes.clear();
}

void dropTextures(std::vector<GLuint>& textures) {
    for (GLuint t : textures)
        if (t) glDeleteTextures(1, &t);
    textures.clear();
}

// El cuerpo del amigo con su cara, su ropa y su arma. Montarlo tarda unas décimas: en un hilo; y aquí, una textura por fotograma
void updateFriendModel(App& app, int i) {
    App::FriendModel& f = app.friendModel[i];
    const f3net::Look* look = app.help.friendLook(i);
    if (!look) {
        if (f.body || f.asked) {
            dropShapes(f.shapes), dropShapes(f.weaponShapes), dropTextures(f.textures), dropTextures(f.fresh);
            f.body = nullptr, f.job = nullptr, f.asked = 0;
        }
        return;
    }
    if (!f.job && f.asked != app.help.lookNumber(i) && app.esm && app.gameData) {
        f.asked = app.help.lookNumber(i);
        f.job = std::make_shared<App::FriendModel::Job>();
        ++app.loaders;
        std::thread([&app, job = f.job, l = *look, esm = app.esm, gd = app.gameData] {
            struct Leaving {
                std::atomic<int>& n;
                ~Leaving() { --n; }
            } leaving{app.loaders};
            auto body = std::make_shared<f3::PlayerBody>();
            std::string why;
            const f3::ActorLook a = f3::lookOf(l);
            job->ok = f3::buildPlayerBody(*esm, *gd, *body, l.outfit, &why, true, &a);
            if (!job->ok) LOGE("cuerpo del amigo: %s", why.c_str());
            else f3::loadPlayerSeat(*gd, f3::vertibirdSeatPose(), *body);  // sin Broken Steel no está, y se le ve de pie
            if (job->ok && !f3::loadPlayerLocomotion(*gd, *body, &why)) LOGE("andar del amigo: faltan %s", why.c_str());
            if (const f3::Record* r = job->ok && l.weapon ? esm->byFormId(l.weapon) : nullptr; r && r->type == f3::fourcc("WEAP"))
                if (!f3::loadPlayerWeapon(*esm, *gd, esm->editorId(*r), *body, &why)) LOGE("arma del amigo: %s", why.c_str());
            std::vector<uint8_t> buf;
            job->images.resize(body->textures.size());
            for (size_t i = 0; i < body->textures.size(); ++i)
                if (gd->read(body->textures[i], buf)) f3::decodeSceneTexture(body->textures[i], buf, job->images[i], 1024);
            job->body = body;
            job->done = true;
        }).detach();
    }
    if (!f.job || !f.job->done) return;
    if (!f.job->ok) return void(f.job = nullptr);  // se queda como estaba, hasta que cambie algo
    if (f.fresh.size() < f.job->images.size()) {
        f3::Image& im = f.job->images[f.fresh.size()];
        f.fresh.push_back(makeTexture(im));
        im = {};
        return;
    }
    dropShapes(f.shapes), dropShapes(f.weaponShapes), dropTextures(f.textures);
    f.textures.swap(f.fresh);
    f.body = f.job->body, f.job = nullptr;
    const f3::PlayerBody& b = *f.body;
    for (size_t si = 0; si < b.model.shapes.size(); ++si) f.shapes.push_back(makeGpuShape(b.model.shapes[si], int(si), true, b.shapeTexture[si], b.textures));
    for (size_t si = 0; si < b.weapon.shapes.size(); ++si) f.weaponShapes.push_back(makeGpuShape(b.weapon.shapes[si], int(si), false, b.weaponTexture[si], b.textures));
    LOGI("cuerpo del amigo: %zu formas, %zu texturas, arma %s", b.model.shapes.size(), b.textures.size(), b.weaponName.c_str());
}

void poseFriend(App& app, int i, const f3net::Pose* p, float dt) {
    app.friendBody[i].update(dt, p, app.friendModel[i].body ? app.friendModel[i].body.get() : app.bodyUp ? app.body.get() : nullptr, [&app](float x, float y, float top, float bottom, float& z) {
        if (app.exterior.active()) return app.exterior.groundHeight(x, y, top, bottom, z);
        return app.ready && app.loaded && app.loaded->collision.groundHeight(x, y, top, bottom, z);
    });
    if (app.friendBody[i].shown()) bodyRows(app, app.friendBody[i].bones(), i, app.coopPalette[i]);
}

void updateHelp(App& app, float dt) {
    if (app.help.busy() != app.helpBusy) {
        app.helpBusy = !app.helpBusy;
        javaBool(app, app.helpBusy ? "hearBeacons" : "dropBeacons");
    }
    if (app.help.linked() && !app.visitWifi) app.visitWifi = true, javaBool(app, "holdWifi");
    // Con el sitio del jugador en pantalla: hasta entonces ni se le ve ni se entra en ningún lado
    const bool here = app.exterior.active() || (app.ready && app.loaded);
    app.help.update(steadySeconds(), app.game.world(), here && !placeLoading(app) && !app.title.active(), app.coopMine ? &app.coopPose : nullptr);
    if (const bool visit = app.help.visit().looking() && app.help.visit().away(); visit != app.debugVisit) {
        app.debugVisit = app.jetpack = visit;  // se enciende al llegar y se apaga al volver
        if (visit) app.game.notify("Jetpack on. Hold B to rise. To go down, look down and move forward.");
    }
    if (here && app.game.active() && !placeLoading(app) && !menuInFront(app) && app.noTextures.exchange(false)) app.game.notify("Own Textures is on, but there is no Textures folder in your Data folder.");
    for (int i = 0; i < App::kFriends; ++i) updateFriendModel(app, i);
    if (app.coop.active()) return;
    int next = app.vertibird.craft.aboard && app.vertibird.seat ? 2 : 1;  // el primero libre de los pasajeros
    for (int i = 0; i < App::kFriends; ++i) {
        f3net::Pose p;
        // La voz viene de su cabeza, y de lejos se sigue oyendo; si está en otro sitio, en los dos oídos
        const bool near = app.help.friendPose(i, p);
        if (near && app.radio.desk.adopt(p.radio)) LOGI("radio del vertibird: la cambia un amigo");
        // En el Vertibird, con un anfitrión de una versión de antes, cada invitado se ve a sí mismo al lado del piloto, y al otro invitado, detrás. El piloto, al segundo detrás
        if (const VertibirdView& v = app.vertibird; near && v.craft.here && p.ride.seat) {
            const bool pilot = p.ride.seat == f3net::Ride::kPilot;
            // Si el anfitrión reparte los asientos, cada uno va en el suyo
            const int his = app.help.crew().known() ? app.help.crew().seatOf(i) : -1;
            f3::seatFriend(p, v.craft, his >= 0 ? his : pilot ? 0 : std::min(next, 3));
            next += !pilot;
        }
        f3a::talker(i, app.help.friendVoice(i), near ? p.eye : nullptr, near ? f3::voiceGain(p.eye, app.player) : 1.0f);
        poseFriend(app, i, near ? &p : nullptr, dt);
    }
}

void updateCoop(App& app, const XrVector3f& headPos, float dt) {
    if (app.coopWanted && app.loadDone && app.esm) {
        app.coopWanted = false;
        javaBool(app, "holdWifi");  // sin ahorro de energía, o los paquetes llegan a tandas
        app.coop.open(app.coopRole, F3_VERSION, dataPrint(*app.esm), app.coopAddress);
    }
    if (!app.coop.active()) return;
    const double now = steadySeconds();
    app.coop.update(now, app.coopMine ? &app.coopPose : nullptr, coopPlace(app), placeLoading(app));
    for (int i = 0; i < App::kFriends; ++i) poseFriend(app, i, i ? nullptr : app.coop.seen(), dt);
    if (app.coop.follow() == f3net::Follow::Do::kLoad) {
        // A la celda del anfitrión, donde está él. La carga empieza en applyMove, como al cruzar una puerta
        const f3net::Pose& h = app.coop.host();
        const f3::Record* to = app.esm->byFormId(h.place);
        const bool world = to && to->type == f3::fourcc("WRLD");
        const std::string cell = to && to->type == f3::fourcc("CELL") ? app.esm->editorId(*to) : "";
        if (!world && cell.empty()) return LOGE("cooperativo: el anfitrión está en %08X, que no es ningún sitio", h.place);
        app.move.wanted = true;
        app.move.world = world ? h.place : 0;
        app.move.cell = cell;
        app.move.pos[0] = h.eye[0], app.move.pos[1] = h.eye[1], app.move.pos[2] = h.feetZ;
        app.move.yaw = -h.headYaw;
        app.move.save = false;
    } else if (app.coop.follow() == f3net::Follow::Do::kBeside) {
        goBeside(app, app.coop.host());
    }
}

// ---------------------------------------------------------------- partida (android/game_vr)
// Placement de una referencia en la celda interior cargada (-1 si no se pinta)
int placementOfRef(const App& app, uint32_t ref) {
    if (!app.loaded) return -1;
    const auto& pl = app.loaded->scene.placements;
    for (size_t i = 0; i < pl.size(); ++i)
        if (pl[i].refId == ref) return int(i);
    return -1;
}

// Personaje, combate y editor de cara: en cuanto están el ESM y los BSA (una vez), antes de la partida nueva
void initSystems(App& app) {
    if (app.systemsUp || !app.loadDone || !app.esm || !app.gameData) return;
    app.systemsUp = true;
    app.idles.init(app.esm.get(), app.gameData.get());
    app.character = std::make_unique<f3::CharacterSystem>(*app.esm);
    std::string err;
    if (!app.character->load(&err)) LOGE("personaje: %s", err.c_str());
    app.character->log = [](const std::string& l) { F3LOG_ONLY("personaje: %s", l.c_str()); };
    if (std::vector<uint8_t> words; app.gameData->read("menus\\falloutdict.txt", words)) app.character->setDictionary(words);
    app.combat.init(app.esm, *app.gameData);
    app.combat.setMakers(makeTexture, makeGpuShape);
    app.bursts.connect(app.combat.combat()->bursts(), *app.gameData, makeTexture, makeGpuShape);
    app.combat.haptic = [&app](float a, float s) { haptic(app, a, int(s * 1000)); };
    app.combat.leftHaptic = [&app](float a, float s) { haptic(app, a, int(s * 1000), 0); };
    app.combat.shake = [&app](float a, float s) { for (int h = 0; h < 2; ++h) haptic(app, a, int(s * 1000), h); };
    app.combat.imageEffect = [&app](uint32_t imad, float strength) {
        // Una explosión tras otra no se acumulan: vale la última
        app.effects.erase(std::remove_if(app.effects.begin(), app.effects.end(), [](const App::Effect& e) { return e.tint > 0; }),
                          app.effects.end());
        App::Effect e{imad, app.animTime, {}, std::max(0.01f, strength)};
        if (f3::loadImageEffect(*app.esm, imad, e.fx) && e.fx.animated) app.effects.push_back(std::move(e));
    };
    app.combat.onPlayerDeath = [&app] {
        LOGI("combate: el jugador ha muerto");
        app.character->playerDied();  // fundido y menú para cargar una partida (character.h)
    };
    app.character->holdWorld = [&app](const std::function<bool(std::function<void()>)>& open) {
        if (app.game.typing()) return true;  // delante está el teclado del código: ni la pausa encima
        f3::GameWorld* w = app.game.world();
        return w && w->holdMenu(open);
    };
    app.character->saves.list = [&app] { return app.game.saveList(); };
    app.character->saves.save = [&app](const std::string& n) { app.game.askSave(n); };
    app.character->saves.load = [&app](const std::string& n) { app.game.askLoad(n); };
    app.character->saves.remove = [&app](const std::string& n) { return app.game.removeSave(n); };
    app.character->saves.card = [&app, last = std::make_shared<std::pair<std::string, f3::SaveCard>>()](const std::string& n) {
        for (const auto& e : app.game.saveEntries()) {
            if (e.name != n) continue;
            const std::string key = n + "/" + std::to_string(e.header.when);
            if (last->first != key) {
                const auto t = f3::titleSave(e.name, e.header, e.player);
                *last = {key, {t.player, t.level, t.when, t.played, app.game.savePicture(n)}};
            }
            return last->second;
        }
        return f3::SaveCard{};
    };
    // Sentado o de pie, desde el menú de pausa: se recalcula la altura de los ojos con la postura de ahora
    app.character->saves.seated = [&app] { return app.seated; };
    app.character->saves.toggleSeated = [&app] { toggleSeated(app); };
    app.character->saves.settings = [&app] { app.title.openSettings(); };
    initMarks(app);
    initHelp(app);
    app.raceMenu.setData(app.esm, app.gameData.get());
    app.raceMenu.onSexChanged = [&app](bool female) {
        if (app.character) app.character->setPlayerFemale(female);
        F3LOG_ONLY("editor de cara: jugador %s", female ? "mujer" : "hombre");
    };
    // Exterior: el combate y los que andan necesitan las celdas que van entrando
    app.textDepth.ray = [&app](const float from[3], const float dir[3], float maxDist) {
        if (app.exterior.active()) return app.exterior.raycast(from, dir, maxDist);
        f3::CollisionWorld::RayHit hit;
        return app.ready && app.loaded && app.loaded->collision.raycast(from, dir, maxDist, hit) ? hit.t : -1.0f;
    };
    app.combat.wallRay = app.textDepth.ray;
    app.exterior.onArea = [&app](f3::CellScene& sc, f3::CollisionWorld& cw, bool up) {
        if (up) app.combat.addArea(&sc, &cw);
        else app.combat.removeArea(&sc);
    };
    app.combat.combat()->objectDeltas = [&app](const f3::CellScene* scene, int placement) {
        if (app.loaded && scene == &app.loaded->scene) return app.doorAnim.shapeDeltas(placement);
        const auto* d = app.exterior.deltas(scene, placement);
        return d ? d : app.extras.deltas(scene, placement);
    };
    app.combat.combat()->terrain = [&app](float x, float y, float& z) {
        return app.exterior.active() && app.exterior.terrainHeight(x, y, z);
    };
    app.exterior.actorPose = [&app](const f3::CellScene& sc, int pi, std::vector<f3::NifXform>& w) {
        const f3::Placement& p = sc.placements[size_t(pi)];
        const f3::ActorRig& rig = sc.rigs[size_t(sc.modelRig[size_t(p.model)])];
        std::vector<f3::IdleObject> inHand;
        if (!app.combat.actorPose(&sc, pi, w)) {
            f3::rigWorld(rig, app.animTime + p.animPhase, w);
            if (app.idles.active(p.refId) && app.idles.pose(p.refId, rig, app.animTime, p.animPhase, w)) app.idles.objects(p.refId, *rig.skeleton, app.animTime, w, inHand);
        }
        turnHead(app, p, *rig.skeleton, w);
        app.combat.notePose(&sc, pi, w, &inHand);  // su arma va con esta pose
        app.textDepth.addActor(sc, p, w);
        return true;
    };
    app.exterior.reannounce();
    app.game.hooks.actors = app.character.get();
    app.game.hooks.character = app.character.get();
    app.game.hooks.combat = app.combat.combat();
    app.game.hooks.race = &app.raceMenu;
    app.pip.character = app.character.get();
    app.pip.data = app.gameData;
    app.character->sceneTriangles = [&app](const float lo[3], const float hi[3], std::vector<f3::CollisionTri>& out) {
        if (app.exterior.active()) app.exterior.trianglesIn(lo, hi, out);
        else if (app.ready && app.loaded) app.loaded->collision.trianglesIn(lo, hi, out);
    };
    app.pip.requestOpen = [&app]() {
        // true: ya está resuelto (abierto por el mundo, o no toca abrirlo porque hay otro menú delante)
        if (app.raceMenu.isOpen()) return true;
        f3::GameWorld* w = app.game.world();
        if (!w) return false;  // sin partida: se abre directamente en el personaje
        return f3::askPipBoy(w);
    };
    app.pip.toggleLight = [&app]() {
        const f3::GameWorld* w = app.game.world();
        if (app.raceMenu.isOpen() || (w && !w->canUsePipBoy())) return;
        const f3::Record* light = app.esm ? app.esm->byEditorId("PipboyLight640") : nullptr;
        if (app.pipLamp.radius <= 0 && (!light || !f3::lightOf(*app.esm, light->formId, app.pipLamp))) return;
        app.pipLight = !app.pipLight;
        if (const f3::Record* s = app.esm->byEditorId(app.pipLight ? "UIPipBoyLightOn" : "UIPipBoyLightOff")) f3a::sound(s->formId, nullptr);
        LOGI("luz del Pip-Boy: %s", app.pipLight ? "encendida" : "apagada");
    };
    LOGI("enchufes: personaje, combate y editor de cara listos");
}

// Sube las formas del arma que tiene ahora el cuerpo
void showWeaponShapes(App& app) {
    f3::PlayerBody& b = *app.body;
    for (GpuShape& g : app.weaponShapes) {
        glDeleteVertexArrays(1, &g.vao);
        glDeleteBuffers(1, &g.vbo);
        glDeleteBuffers(1, &g.ibo);
    }
    app.weaponShapes.clear();
    for (size_t si = 0; si < b.weapon.shapes.size(); ++si)
        app.weaponShapes.push_back(makeGpuShape(b.weapon.shapes[si], int(si), false, b.weaponTexture[si], b.textures));
    LOGI("arma en la mano: %s, %zu formas", b.weaponName.c_str(), b.weapon.shapes.size());
}

// Cambia el modelo del arma de la mano derecha (EquipItem de un WEAP).
// Lo mismo sin parar el juego: lee en otro hilo y, cuando está, sube una textura por fotograma. Se llama cada fotograma
// mientras el arma equipada no sea la de la mano
void bringWeapon(App& app, uint32_t weap) {
    auto& l = app.weaponLoad;
    if (l && (l->weapon != weap || l->from != app.body)) {
        // Ya no es esa, o el cuerpo es otro: se tira al acabar de leerse
        if (l->done.valid() && l->done.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        if (!l->textures.empty()) glDeleteTextures(GLsizei(l->textures.size()), l->textures.data());
        l.reset();
    }
    if (!l) {
        const f3::Record* r = app.esm->byFormId(weap);
        if (!r) {
            app.weaponModel = weap;
            return;
        }
        l = std::make_unique<App::WeaponLoad>();
        l->weapon = weap, l->from = app.body, l->body = std::make_shared<f3::PlayerBody>(*app.body);
        l->done = std::async(std::launch::async, [load = l.get(), esm = app.esm, data = app.gameData, edid = app.esm->editorId(*r)] {
            const size_t old = load->body->textures.size();
            load->ok = f3::loadPlayerWeapon(*esm, *data, edid, *load->body, &load->why);
            std::vector<uint8_t> buf;
            for (size_t i = old; load->ok && i < load->body->textures.size(); ++i) {
                load->images.emplace_back();
                if (data->read(load->body->textures[i], buf)) f3::decodeSceneTexture(load->body->textures[i], buf, load->images.back(), 1024);
            }
        });
        return;
    }
    if (l->done.valid()) {
        if (l->done.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        l->done.get();
    }
    if (l->up < l->images.size()) {
        l->textures.push_back(makeTexture(l->images[l->up]));
        l->images[l->up++] = {};
        return;
    }
    app.weaponModel = weap;
    if (!l->ok) LOGE("arma: %s", l->why.c_str());  // y sigue: el cuerpo viene sin arma; si no, se quedaba a la vista la de antes
    // El asiento se pone en el cuerpo de ahora, y ha podido cambiar mientras tanto
    l->body->seat = app.body->seat;
    std::memcpy(l->body->seatEye, app.body->seatEye, sizeof(l->body->seatEye));
    app.body = l->body;
    app.bodyTextures.insert(app.bodyTextures.end(), l->textures.begin(), l->textures.end());
    l.reset();
    showWeaponShapes(app);
}

// Vuelve a montar el cuerpo del jugador con la ropa que lleva y su raza, sexo y edad de ahora. Va en el hilo
// principal (tarda unas décimas): solo cuando nadie más lee los BSA.
void rebuildBody(App& app) {
    auto body = std::make_shared<f3::PlayerBody>();
    std::string why;
    if (!f3::buildPlayerBody(*app.esm, *app.gameData, *body, app.character->playerOutfit(), &why, true)) {
        LOGE("cuerpo del jugador: %s", why.c_str());
        return;
    }
    if (!f3::loadPlayerLocomotion(*app.gameData, *body, &why)) LOGE("andar: faltan %s", why.c_str());
    if (app.weaponModel)
        if (const f3::Record* r = app.esm->byFormId(app.weaponModel))
            if (!f3::loadPlayerWeapon(*app.esm, *app.gameData, app.esm->editorId(*r), *body, &why)) LOGE("arma: %s", why.c_str());
    for (auto* shapes : {&app.bodyShapes, &app.weaponShapes}) {
        for (GpuShape& g : *shapes) {
            glDeleteVertexArrays(1, &g.vao);
            glDeleteBuffers(1, &g.vbo);
            glDeleteBuffers(1, &g.ibo);
        }
        shapes->clear();
    }
    for (GLuint t : app.bodyTextures)
        if (t) glDeleteTextures(1, &t);
    app.bodyTextures.clear();
    std::vector<uint8_t> buf;
    app.bodyImages.clear();
    app.bodyImages.resize(body->textures.size());
    for (size_t i = 0; i < body->textures.size(); ++i)
        if (app.gameData->read(body->textures[i], buf)) f3::decodeSceneTexture(body->textures[i], buf, app.bodyImages[i], 1024);
    app.body = body;
    app.bodyHeight = std::clamp(body->scale, 0.5f, 1.2f);
    app.bodyState = {};
    app.seatLoaded.clear();  // la postura del asiento va en el cuerpo: se vuelve a cargar
    app.bodyPalette.clear();
    app.weaponShown = false;
    app.bodyUp = false;
    uploadBody(app);
    LOGI("cuerpo del jugador: %zu formas, altura %.2f", body->model.shapes.size(), body->scale);
}

// Personajes de la celda cuya cara o raza ha cambiado (MatchRace...): se montan otra vez y se suben a la GPU
void refreshFaces(App& app, const std::vector<uint32_t>& bases) {
    f3::CellScene& scene = app.loaded->scene;
    size_t firstTexture = 0;
    std::vector<int> models = f3::refreshActors(*app.esm, *app.gameData, scene, bases, &firstTexture);
    std::vector<uint8_t> buf;
    for (size_t i = firstTexture; i < scene.textures.size(); ++i) {
        f3::Image im;
        if (app.gameData->read(scene.textures[i], buf)) f3::decodeSceneTexture(scene.textures[i], buf, im, 1024);
        app.textures.push_back(makeTexture(im));
    }
    for (int mi : models) {
        const f3::NifModel& m = scene.models[size_t(mi)];
        std::vector<GpuShape> shapes;
        for (size_t si = 0; si < m.shapes.size(); ++si)
            shapes.push_back(makeGpuShape(m.shapes[si], int(si), scene.modelRig[size_t(mi)] >= 0, scene.shapeTexture[size_t(mi)][si], scene.textures));
        app.models.push_back(std::move(shapes));
    }
    app.uploadedModels = scene.models.size();
    LOGI("caras: %zu modelos montados otra vez", models.size());
}

// Al muerto al que le han quitado ropa se le ve sin ella. Montarlo tarda unas décimas: en un hilo, y de uno en uno
void updateUndressed(App& app, bool interior) {
    f3::GameWorld* w = app.game.world();
    if (!w) return;
    for (uint32_t ref : app.character->takeUndressed()) app.undressNext.insert(ref);
    const auto sceneOf = [&](uint32_t ref) -> const f3::CellScene* {
        if (const f3::CellScene* s = app.extras.sceneOf(ref)) return s;
        if (app.exterior.active()) return app.exterior.sceneOf(ref);
        if (interior)
            for (const f3::Placement& p : app.loaded->scene.placements)
                if (p.refId == ref) return &app.loaded->scene;
        return nullptr;
    };
    if (app.undress && app.undress->done) {
        App::Undress& u = *app.undress;
        // Si ya no está aquí, al volver a cargar su sitio se monta como ha quedado
        if (u.ok && u.loads == w->loads() && !app.undressNext.count(u.ref) && !app.extras.swapActor(u.ref, u.made) && !(app.exterior.active() && app.exterior.swapActor(u.ref, u.made)) && interior) {
            f3::CellScene& sc = app.loaded->scene;
            for (size_t pi = 0; pi < sc.placements.size(); ++pi) {
                if (sc.placements[pi].refId != u.ref || !sc.placements[pi].actor) continue;
                const size_t had = sc.textures.size();
                const int mi = f3::addActorModel(sc, u.made);
                for (size_t i = had; i < sc.textures.size(); ++i) app.textures.push_back(makeTexture(u.made.images[sc.textures[i]]));
                const f3::NifModel& m = sc.models[size_t(mi)];
                std::vector<GpuShape> shapes;
                for (size_t si = 0; si < m.shapes.size(); ++si) shapes.push_back(makeGpuShape(m.shapes[si], int(si), sc.modelRig[size_t(mi)] >= 0, sc.shapeTexture[size_t(mi)][si], sc.textures));
                app.models.push_back(std::move(shapes));
                app.uploadedModels = sc.models.size();
                sc.placements[pi].model = mi;
                if (pi < app.palettes.size()) app.palettes[pi].clear();
                break;
            }
        }
        LOGI("ropa: %08X sin lo que le han quitado%s", u.ref, u.ok ? "" : " (no se ha podido montar)");
        app.undress = nullptr;
    }
    while (!app.undress && !app.undressNext.empty()) {
        const uint32_t ref = *app.undressNext.begin();
        app.undressNext.erase(app.undressNext.begin());
        const f3::CellScene* sc = sceneOf(ref);
        const uint32_t base = sc ? w->baseOf(ref) : 0;
        if (!base) continue;
        app.undress = std::make_shared<App::Undress>();
        app.undress->ref = ref, app.undress->loads = unsigned(w->loads());
        ++app.loaders;
        std::thread([&app, job = app.undress, base, have = sc->textures, esm = app.esm, gd = app.gameData] {
            struct Leaving {
                std::atomic<int>& n;
                ~Leaving() { --n; }
            } leaving{app.loaders};
            job->ok = f3::buildClothed(*esm, *gd, job->ref, base, have, job->made);
            job->done = true;
        }).detach();
    }
}

// Los gestos de este fotograma: guarda y saca armas, y pone el estimulante
f3::VrHandsOutput updateHands(App& app, float dt, bool rightGrip, bool leftGrip, bool enabled) {
    f3::GameWorld* w = app.game.world();
    if (!w || !app.character) return {};
    f3::CharacterSystem& c = *app.character;
    if (!app.hands.log) app.hands.log = [](const std::string& s) { LOGI("%s", s.c_str()); };
    if (app.handsLoads != w->loads()) {  // otra partida: las suyas
        app.handsLoads = w->loads();
        app.hands.reset();
        for (int i = 0; i < f3::VrHands::kSlots; ++i) app.hands.setSlot(i, w->bodySlots[i]);
    }
    f3::VrHandsInput in;
    in.dt = dt;
    in.enabled = enabled && w->fightingEnabled() && app.playerScale >= 0.9f && !app.bodyPalette.empty() && !c.playerDead();
    std::memcpy(in.head, app.headLevel, sizeof(in.head));
    in.bodyYaw = app.bodyState.yaw;
    in.scale = playerSize(app);
    const bool grips[2] = {leftGrip, rightGrip};
    for (int h = 0; h < 2; ++h) {
        auto& o = in.hand[h];
        o.valid = app.rawHand[h].valid, o.grip = grips[h];
        o.busy = app.loose.held(h ? 0 : 1) != 0 || (app.combat.combat()->grabbingBody() && app.dragHand == h);
        std::memcpy(o.pos, app.rawHand[h].pos, sizeof(o.pos));
        std::memcpy(o.elbow, app.elbowAt[h], sizeof(o.elbow));
        std::memcpy(o.wrist, app.wristAt[h], sizeof(o.wrist));
    }
    in.draw = HandInput::get().on() && HandInput::get().out().draw, in.stow = HandInput::get().on() && HandInput::get().out().stow;
    in.toggle = std::exchange(app.gripToggle, false);
    in.weapon = c.playerWeapon();
    in.locked = in.weapon && c.playerLocked(in.weapon);
    const auto isLong = [&c](uint32_t id) {
        const f3::WeaponStats* s = c.weaponStats(id);
        return s && f3::weaponIsLong(s->anim);
    };
    in.weaponLong = in.weapon && app.weaponShown && isLong(in.weapon);
    if (in.weaponLong) {
        float muzzle[3], dir[3];
        f3::weaponPoints(*app.body, app.weaponWorld, muzzle, dir, in.grip, in.tip);
        if (app.body->gun) {
            std::memcpy(in.tip, muzzle, sizeof(in.tip));
            in.hasFore = app.body->hasForeGrip;
            app.weaponWorld.apply(app.body->foreGrip, in.fore);
            in.gap = f3::weaponGap(*app.body, app.weaponWorld, in.hand[0].pos);
        }
    }
    in.holsters = app.options.holsters, in.chest = app.options.chestStimpak, in.twoHands = app.options.twoHands;
    if (HandInput::get().on()) in.closer = 0.7f;  // sin mandos, tocándola: el puño cerrado al aire es para andar
    in.has = [&c](uint32_t id) { return c.itemCount(f3::CharacterSystem::kPlayerRef, id) > 0; };
    in.isLong = isLong;
    in.stimpak = [&]() -> uint32_t {
        for (const char* id : {"Stimpak", "SuperStimpak"})
            if (const f3::Record* r = app.esm->byEditorId(id); r && c.itemCount(f3::CharacterSystem::kPlayerRef, r->formId) > 0) return r->formId;
        return 0;
    };
    in.helpCompanion = [&](uint32_t item, const float* hand) {
        if (in.has(item) && app.help.raise(hand, f3::CollisionWorld::kRadius + 10 * in.scale)) {  // un amigo caído, en la campaña
            c.removeItem(f3::CharacterSystem::kPlayerRef, item, 1, true);
            return true;
        }
        auto* combat = app.combat.combat();
        if (!combat || app.coop.guest() || !in.has(item)) return false;
        for (const auto& a : combat->combatants()) {
            if (a.off || a.state == f3::Combatant::kDead || a.health <= 0 || !w->isTeammate(a.ref)) continue;
            const float dx = hand[0] - a.pos[0], dy = hand[1] - a.pos[1], dz = hand[2] - a.pos[2];
            if (dz < 0.2f * a.height || dz > a.height || std::hypot(dx, dy) > a.radius + 5 * in.scale) continue;
            if (!combat->canSee(a, in.head)) continue;
            const double before = c.getAV(a.ref, f3::av::Health);
            if (before <= 0 || before >= c.getPermanentAV(a.ref, f3::av::Health)) continue;
            c.cast(a.ref, item, f3::CharacterSystem::kPlayerRef);
            if (c.getAV(a.ref, f3::av::Health) <= before) return false;
            c.removeItem(f3::CharacterSystem::kPlayerRef, item, 1, true);
            return true;
        }
        return false;
    };
    const f3::VrHandsOutput out = app.hands.update(in);
    if (out.change) {
        if (out.equip) c.useItem(out.equip);
        else if (in.weapon) c.useItem(in.weapon);
    }
    // Una sola vez, con el arma ya un rato en la mano; a quien lo haga antes por su cuenta, nunca. Sin mandos hay otras pistas
    if (!app.options.holsterTold && in.holsters) {
        const bool ready = in.weapon && app.weaponShown && !in.locked && !HandInput::get().on() && !menuInFront(app);
        app.holsterWait = ready ? app.holsterWait + in.dt : 0;
        if (app.holsterWait > 8) app.game.notify(app.options.gripStow ? "Squeeze the right grip to put your weapon away or draw it again. At your hip or over your shoulder, it goes in that holster"
                                                                    : "Squeeze the right grip at your hip or over your shoulder to put your weapon in that holster or draw it again");
        if (out.change || app.holsterWait > 8) {
            app.options.holsterTold = true;
            if (!app.options.save(optionsPath(app))) LOGE("ajustes: no se pueden guardar en %s", optionsPath(app).c_str());
        }
    }
    if (out.inject) c.useItem(out.inject);
    for (int h = 0; h < 2; ++h)
        if (out.buzz[h] > 0) haptic(app, out.buzz[h], out.buzz[h] > 0.7f ? 160 : 40, h);
    for (int i = 0; i < f3::VrHands::kSlots; ++i) w->bodySlots[i] = app.hands.slot(i);
    return out;
}

// Lo que se pinta en el cuerpo y en el puño por esos gestos
void showWorn(App& app) {
    std::vector<CombatVr::Worn> worn;
    const f3::CellScene* light = app.exterior.active() ? &app.exterior.lighting() : app.ready && app.loaded ? &app.loaded->scene : nullptr;
    if (app.character && app.game.active() && !app.bodyPalette.empty()) {
        for (int i = 0; app.options.holsters && i < f3::VrHands::kSlots; ++i)
            if (const f3::WeaponStats* s = app.hands.slot(i) ? app.character->weaponStats(app.hands.slot(i)) : nullptr) {
                CombatVr::Worn w;
                w.model = s->lyingModel(), w.weapon = s->formId, w.slot = i;
                worn.push_back(std::move(w));
            }
        if (const int h = app.hands.stimHand(); h >= 0 && app.rawHand[h].valid) {
            const f3::Record* r = app.esm->byFormId(app.hands.stim());
            std::vector<f3::SubRecord> subs;
            std::vector<uint8_t> scratch;
            CombatVr::Worn w;
            if (r && app.esm->subRecords(*r, subs, scratch))
                for (const f3::SubRecord& s : subs)
                    if (s.type == f3::fourcc("MODL")) w.model.assign(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size));
            f3::stimpakPlace(*app.body, h, app.handBone[h], w.m);
            if (!w.model.empty()) worn.push_back(std::move(w));
        }
    }
    app.combat.setWorn(std::move(worn), light, app.headLevel, app.bodyState.yaw, playerSize(app));
}

// La mira del arma que lleva en la mano, si la tiene
void updateScope(App& app, uint32_t w) {
    if (app.scopeWeapon == w || (w && app.weaponModel != w)) return;
    app.scopeWeapon = w;
    app.scopeAt = {};
    app.scopeZoom = 1;
    const f3::WeaponStats* s = w ? app.character->weaponStats(w) : nullptr;
    if (!s || !(s->flags1 & 0x04) || !app.body || !app.body->hasWeapon()) return;
    app.scopeZoom = f3::scopeZoom(s->sightFov);
    if (app.scopeZoom > 1.1f) app.scopeAt = f3::scopeFit(app.body->weapon);
    if (app.scopeAt.ok) LOGI("mira: %s aumenta %.1f", s->edid.c_str(), app.scopeZoom);
}

// Cada fotograma, con la partida: personaje y combate
void updateSystems(App& app, float dt, const XrPosef& head) {
    if (!app.systemsUp) return;
    // El combate conoce la celda interior en cuanto está en la GPU
    bool interior = app.ready && app.loaded && !app.exterior.active();
    if (interior && !app.combatScene) {
        app.combat.setScene(&app.loaded->scene, &app.loaded->collision);
        app.combatScene = true;
    }
    if (app.character) {
        app.character->tick(dt);
        // Ropa, sexo, raza y edad: se rehacen el cuerpo y los personajes cambiados, cuando nadie más lee los BSA (ni
        // carga, ni exterior, ni la vista previa del editor de cara)
        if (app.character->takeBodyDirty()) app.bodyStale = true;
        uint32_t rev = f3::FaceState::get().revision();
        if (interior && app.loadDone && !app.raceMenu.isOpen() && app.game.active()) {
            if (rev != app.facesSeen) {
                std::vector<uint32_t> bases = f3::FaceState::get().changedSince(app.facesSeen);
                app.facesSeen = rev;
                auto me = std::find(bases.begin(), bases.end(), f3::kFacePlayerNpc);
                if (me != bases.end()) {
                    app.bodyStale = true;
                    bases.erase(me);
                }
                if (!bases.empty()) refreshFaces(app, bases);
            }
        }
        // El cuerpo, también en el exterior (los BSA los pueden leer varios hilos)
        const bool playing = interior || (app.exterior.active() && app.exterior.ready(app.player));
        if (app.exterior.active() && rev != app.facesSeen) {
            std::vector<uint32_t> bases = f3::FaceState::get().changedSince(app.facesSeen);
            app.facesSeen = rev;
            if (std::find(bases.begin(), bases.end(), f3::kFacePlayerNpc) != bases.end()) app.bodyStale = true;
        }
        if (playing && app.loadDone && !app.raceMenu.isOpen() && app.game.active() && app.bodyStale && app.bodyLoaded && app.bodyUp) {
            app.bodyStale = false;
            rebuildBody(app);
        }
        if (app.loadDone && app.game.active()) updateUndressed(app, interior);
        // Arma del jugador (EquipItem de los guiones o el Pip-Boy): al combate y, si cambia, el modelo de la mano
        // SEGUIR AQUÍ (menú de la muerte): el personaje ya no está muerto, el combate tampoco
        if (app.combat.combat()->playerDead() && !app.character->playerDead()) app.combat.combat()->revivePlayer();
        uint32_t w = app.character->playerWeapon();
        if (w != app.equippedWeapon) {
            app.equippedWeapon = w;
            if (w) app.combat.combat()->equipPlayerWeapon(w);
            else app.combat.combat()->unequipPlayerWeapon();
            LOGI("combate: el jugador empuña %08X", w);
        }
        // Modelo del arma en la mano
        if (w && w != app.weaponModel && app.bodyUp && app.body && app.loadDone)
            bringWeapon(app, w);
        updateScope(app, w);
        for (const std::string& n : app.character->takeNotices()) F3LOG_ONLY("personaje: %s", n.c_str());
    }
    // Editor de cara: los sticks eligen y cambian, A o el gatillo aceptan, B cierra
    if (app.raceMenu.isOpen()) {
        XrActionStateGetInfo gi{XR_TYPE_ACTION_STATE_GET_INFO};
        XrActionStateVector2f mv{XR_TYPE_ACTION_STATE_VECTOR2F}, tv{XR_TYPE_ACTION_STATE_VECTOR2F};
        gi.action = app.moveAction;
        HandInput::get().stick(app.session, &gi, &mv);
        gi.action = app.turnAction;
        HandInput::get().stick(app.session, &gi, &tv);
        RaceMenuInput in;
        const XrVector2f& st = tv.isActive && (std::fabs(tv.currentState.x) + std::fabs(tv.currentState.y) > 0.1f)
                                   ? tv.currentState : mv.currentState;
        in.stickX = st.x;
        in.stickY = st.y;
        in.select = app.gameInput.select;
        XrActionStateBoolean b{XR_TYPE_ACTION_STATE_BOOLEAN};
        gi.action = app.pip.backAction;
        in.back = app.pip.backAction != XR_NULL_HANDLE && XR_SUCCEEDED(HandInput::get().boolean(app.session, &gi, &b)) &&
                  b.isActive && b.currentState;
        app.raceMenu.update(dt, head, in);
    }
    // Combate: arma de la mano derecha, gatillo y X (después de updateBody)
    CombatVrInput ci;
    ci.dt = dt, ci.frameDt = app.frameDt;
    ci.animTime = app.animTime;
    // El cuerpo al que apuntan y dan, donde está la cabeza: con el sofá lejos del centro de la zona de juego, les daban al centro
    std::memcpy(ci.feet, app.feetWorld, sizeof(ci.feet));
    std::memcpy(ci.eye, app.feetWorld, sizeof(ci.eye));
    // Los ojos de verdad: agachado o sentado los enemigos ven y apuntan más abajo, y una mesa o un muro bajo tapan
    const float stand = (app.bodyUp && app.body ? app.body->eyeHeight : 120.0f) * app.playerScale * app.bodyHeight, eyes = app.eyeWorld[2] - app.feetWorld[2];
    ci.eye[2] += eyes > 0 && eyes < stand * 1.5f ? std::clamp(eyes, std::min(25.0f, stand), stand) : stand;
    ci.weaponShown = app.weaponShown;
    ci.running = app.gait.running();
    ci.body = app.body.get();
    ci.weaponWorld = app.weaponWorld;
    ci.weaponStill = app.bodyState.weaponStill;
    const bool talking = app.game.world() && app.game.world()->conversationWith();
    const bool clear = !menuInFront(app) && !app.pip.open && !app.cine.on && !talking;
    ci.aimDot = app.options.laserDot && clear;
    // Con el Pip-Boy en el brazo, también: es donde se elige el arma
    ci.ammo = clear || (app.pip.open && app.pip.showView && !app.game.menuOpen() && !app.raceMenu.isOpen() && !app.title.active() &&
                        !app.loading.active() && !app.video.active() && !app.cine.on && !talking && !app.combat.vatsActive());
    bool menus = app.game.menuOpen() || app.raceMenu.isOpen() || pipboyCapturesInput(app.pip);
    ci.trigger = app.fireHeld && !menus ? 1.0f : 0.0f;
    ci.triggerBlocked = app.triggerUses && (app.aimedDoor >= 0 || app.aimedUsable != 0 || app.aimedOrigami);
    ci.reload = app.reloadHeld && !menus;
    ci.vats = app.vatsHeld && !menus;
    // El gatillo que ha cambiado de pestaña no dispara ni entra en V.A.T.S. al cerrar el menú: hay que soltarlo
    app.fireSpent = app.fireHeld && (menus || app.fireSpent);
    app.vatsSpent = app.vatsHeld && (menus || app.vatsSpent);
    if (app.fireSpent) ci.trigger = 0;
    if (app.vatsSpent) ci.vats = false;
    ci.menus = menus || app.title.active() || app.loading.active() || app.video.active();
    if (!ci.menus) {
        std::memcpy(ci.leftStick, app.leftStick, sizeof ci.leftStick);
        ci.accept = app.aDown, ci.back = app.jumpHeld;
    }
    std::memcpy(ci.head, app.eyeWorld, sizeof ci.head);
    ci.stageYaw = yawOf(head.orientation), ci.headYaw = app.playerYaw + ci.stageYaw;
    // Grip derecho sin panel de por medio: coge lo que toca la mano; si no, agarra a un muerto y lo arrastra; y si
    // tampoco, coge lo que se mira de cerca (los juguetes de CG01)
    bool gripDown = false, gripEdge = false, gripFree = false;
    f3::LooseObjects::Hand hand, left;
    f3::GameWorld* gw = app.game.world();
    {
        XrActionStateGetInfo gi{XR_TYPE_ACTION_STATE_GET_INFO};
        gi.action = app.grabAction;
        XrActionStateBoolean g{XR_TYPE_ACTION_STATE_BOOLEAN};
        HandInput::get().boolean(app.session, &gi, &g);
        const bool grip = g.isActive && g.currentState;
        gripDown = grip && !menus && !app.pip.grabbing;
        gripEdge = gripDown && !app.gripWas && gw && app.combat.combat()->vatsMode() == 0 && gw->activationEnabled() && !app.game.movementLocked() && !app.video.active();
        const bool pressed = gripDown && !app.gripWas;
        app.gripWas = grip;
        hand.valid = app.rightHandValid;
        std::memcpy(hand.pos, app.rightHandPos, sizeof(hand.pos));
        std::memcpy(hand.rot, app.rightHandRot, sizeof(hand.rot));
        if (!grip) app.loose.release();
        // La izquierda, igual, pero solo lo que toca
        left.valid = app.rawHand[0].valid;
        std::memcpy(left.pos, app.rawHand[0].pos, sizeof(left.pos));
        std::memcpy(left.rot, app.rawHand[0].rot, sizeof(left.rot));
        const bool leftGrip = app.leftGrip && left.valid;
        bool leftDown = leftGrip && !menus;
        const bool free = gw && app.combat.combat()->vatsMode() == 0 && !app.game.movementLocked() && !app.video.active();
        bool leftEdge = leftDown && !app.leftGripWas && free && gw->activationEnabled();
        app.leftGripWas = leftGrip;
        if (!leftGrip) app.loose.release(1);
        // Antes que nada, lo que lleva en el cuerpo
        const f3::VrHandsOutput did = updateHands(app, dt, grip, leftGrip, !menus && !app.pip.open && !app.pip.grabbing && !app.loading.active() && free && (gw->activationEnabled() || gw->visiting()));
        if (did.taken[1]) gripDown = gripEdge = false;
        // Sin mandos no: el puño cerrado es para andar. Y con las dos manos en el arma se aprieta para sujetarla
        gripFree = pressed && !did.taken[1] && free && !app.pip.open && !app.loading.active() && !HandInput::get().on() && !app.hands.twoHanded();
        if (!HandInput::get().out().palm) app.grabNear = false, app.grabNearWait = 0;
        else if ((app.grabNearWait -= dt) <= 0) app.grabNearWait = 0.1f, app.grabNear = free && gw->activationEnabled() && app.loose.nearest(gw->grabCandidates(), hand) != 0;
        if (did.taken[0]) leftDown = leftEdge = false;
        for (int side = 0; side < 2; ++side) {
            if (!(side ? leftEdge : gripEdge)) continue;
            const f3::LooseObjects::Hand& h = side ? left : hand;
            const std::vector<uint32_t> can = gw->grabCandidates();
            if (const uint32_t id = app.loose.nearest(can, h); id && app.loose.grab(id, h, can, side)) haptic(app, 0.4f, 50, side ? 0 : 1);
        }
        const bool drag[2] = {leftDown && !app.loose.held(1), gripDown && !app.loose.held()};
        const int dragWas = app.dragHand;
        if (!drag[app.dragHand] || !app.combat.combat()->grabbingBody()) app.dragHand = drag[1] ? 1 : 0;
        ci.grab = drag[app.dragHand] && app.dragHand == dragWas && app.playerScale >= 0.9f;  // al cambiar de mano, otra pulsación
        ci.handPose = app.dragHand ? app.rightHandValid : left.valid;
        std::memcpy(ci.hand, app.dragHand ? app.rightHandPos : left.pos, sizeof(ci.hand));
    }
    ci.stick[0] = app.rightStick[0], ci.stick[1] = app.rightStick[1];
    // Pelear (golpes, disparos y V.A.T.S.) lo deciden los guiones con DisablePlayerControls, como en el original,
    // también de niño: en la fiesta y en el examen está quitado; con la cucaracha y en el pasillo del examen, no
    if (f3::GameWorld* w = app.game.world())
        ci.fight = w->fightingEnabled();
    // Con algo en la mano no se dispara, no se golpea y no se entra en V.A.T.S. (el gatillo no podría elegir)
    app.handBusy = app.loose.held() ? 0.4f : std::max(0.0f, app.handBusy - dt);
    if (app.loose.held()) ci.trigger = 0, ci.vats = false;
    if (app.radio.pointed) ci.trigger = 0;  // ese gatillo es de la pantalla del Vertibird
    if (app.handBusy > 0) ci.fight = false;
    // Sin arma pegan las dos manos, si no llevan nada ni sujetan el panel
    const bool bare = gw && ci.fight && !menus && !app.pip.open && app.character && !app.character->playerWeapon();
    for (int h = 0; h < 2; ++h) {
        ci.fistPose[h] = bare && app.rawHand[h].valid && !app.loose.held(h ? 0 : 1) && app.hands.stimHand() != h &&
                         !(app.combat.combat()->grabbingBody() && app.dragHand == h);
        std::memcpy(ci.fist[h], app.rawHand[h].pos, sizeof(ci.fist[h]));
        app.fistShut[h] = ci.fistPose[h] && app.combat.combat()->vatsMode() == 0 && (h ? ci.trigger > 0 && !ci.triggerBlocked : ci.vats);
    }
    for (int h = 0; h < 2; ++h)
        ci.fistShut[h] = ci.fistPose[h] && app.combat.combat()->vatsMode() == 0 && HandInput::get().shut(h) && HandInput::get().shape(h).curl[0] > 0.55f;
    app.combat.update(ci);
    if (gripEdge && !app.loose.held() && !app.combat.combat()->grabbingBody() && app.aimedGrab &&
        app.loose.grab(app.aimedGrab, hand, gw->grabCandidates()))
        haptic(app, 0.4f, 50);
    app.gripToggle = gripFree && app.options.gripStow && !app.loose.held() && !app.combat.combat()->grabbingBody();
    if (gw && !menus) app.loose.update(dt, hand, app.stepEase.feet(app.player[2]), &left);
    showWorn(app);
    if (!app.game.active()) app.combat.tickWithoutGame(dt);
}

// Las referencias sueltas: de dónde sale su estado y cómo se suben a la GPU
void connectExtras(App& app) {
    app.extras.describe = [&app](uint32_t ref, f3::RefPlace& p) {
        if (f3::isFestive(ref)) {  // un adorno de Año Nuevo
            const f3::RefPlace* at = f3::newYearSeason ? f3::festiveRef(coopPlace(app), ref) : nullptr;
            if (at) p = *at;
            return at != nullptr;
        }
        f3::GameWorld* w = app.game.world();
        if (!w || !w->enabled(ref) || !w->sameSpaceAsPlayer(ref) || !w->refPos(ref, p.pos)) return false;
        w->refRot(ref, p.rot);
        p.ref = ref;
        p.base = w->refBase(ref);
        p.look = w->objectLook(ref);
        return p.base != 0;
    };
    app.extras.siteReady = [&app](const f3::RefPlace& p) { return app.exterior.active() ? app.exterior.ready(p.pos) : app.ready; };
    app.extras.inScene = [&app](uint32_t ref) {
        return app.exterior.active() ? app.exterior.hasRef(ref) : placementOfRef(app, ref) >= 0;
    };
    app.extras.ground = [&app](float x, float y, float top, float bottom, float& z) {
        if (app.exterior.active()) return app.exterior.groundHeight(x, y, top, bottom, z, false);  // sin subirse a los muebles
        return app.ready && app.loaded && app.loaded->collision.groundHeight(x, y, top, bottom, z, false);
    };
    app.extras.inFurniture = app.exterior.inFurniture = [&app](uint32_t ref) {
        f3::GameWorld* w = app.game.world();
        return w && w->sitting(ref);
    };
    app.extras.waterLine = app.exterior.waterLine = [&app](uint32_t ref, const float pos[3]) {
        f3::GameWorld* w = app.game.world();
        return !app.systemsUp || (w && w->sitting(ref)) ? pos[2] : app.combat.combat()->waterLine(ref, pos);
    };
    app.extras.makeTexture = [](const f3::Image& im) { return makeTexture(im); };
    app.extras.makeShape = [](const f3::CellScene& sc, size_t mi, size_t si) {
        return makeGpuShape(sc.models[mi].shapes[si], int(si), sc.modelRig[mi] >= 0, sc.shapeTexture[mi][si], sc.textures);
    };
    app.loose.place = [&app](uint32_t ref, const f3::NifModel*& model, const float*& m) {
        f3::GameWorld* w = app.game.world();
        if (!w || !w->enabled(ref)) return false;
        if (app.extras.place(ref, model, m)) return true;
        if (app.exterior.active()) return app.exterior.place(ref, model, m);
        const int pi = app.ready ? placementOfRef(app, ref) : -1;
        if (pi < 0) return false;
        const f3::Placement& p = app.loaded->scene.placements[size_t(pi)];
        if (p.hidden || p.actor) return false;
        model = &app.loaded->scene.models[size_t(p.model)];
        m = p.m;
        return true;
    };
    app.loose.move = [&app](uint32_t ref, const float pos[3], const float rot[3]) {
        if (app.extras.moveRef(ref, pos, rot)) return;
        if (app.exterior.active()) {
            app.exterior.moveRef(ref, pos, rot);
            return;
        }
        const int pi = placementOfRef(app, ref);
        if (pi < 0) return;
        f3::Placement& p = app.loaded->scene.placements[size_t(pi)];
        f3::movePlacement(p, pos, rot);
        f3::relight(app.loaded->scene, p);
    };
    app.loose.unsolid = [&app](uint32_t ref) {
        if (app.extras.setSolid(ref, false)) return;
        if (app.exterior.active()) app.exterior.setSolid(ref, false);
        else if (const int pi = placementOfRef(app, ref); pi >= 0) app.loaded->collision.setEnabled(pi, false);
    };
    app.loose.onGrab = [&app](uint32_t ref, bool on) {
        LOGI("agarrar: %08X %s", ref, on ? "en la mano" : "suelto");
        if (f3::GameWorld* w = app.game.world()) w->grabbed(ref, on);
    };
    app.loose.onRest = [&app](uint32_t ref, const float pos[3], const float rot[3]) {
        LOGI("agarrar: %08X se queda en (%.0f, %.0f, %.0f)", ref, pos[0], pos[1], pos[2]);
        if (f3::GameWorld* w = app.game.world()) w->leftAt(ref, pos, rot);
    };
    app.loose.gather = [&app](const float lo[3], const float hi[3], std::vector<f3::CollisionTri>& out) {
        if (app.exterior.active()) app.exterior.trianglesIn(lo, hi, out);
        else if (app.ready && app.loaded) app.loaded->collision.trianglesIn(lo, hi, out);
        for (const auto& b : app.extras.batches()) b->collision.trianglesIn(lo, hi, out);
    };
    // Andando contra ello se aparta (LooseObjects::walk)
    app.loose.touching = [&app](const float pos[3], float reach, std::vector<uint32_t>& out) {
        if (app.exterior.active()) {
            app.exterior.looseNear(pos, reach, out);
        } else if (app.ready && app.loaded) {
            std::vector<int> at;
            app.loaded->collision.looseNear(pos, reach, at);
            for (int i : at) out.push_back(app.loaded->scene.placements[size_t(i)].refId);
        }
        app.extras.looseNear(pos, reach, out);
    };
    app.loose.pushable = [&app](uint32_t ref) { return app.game.world() && app.game.world()->pushable(ref); };
    app.loose.nearby = [&app] { return app.game.world() ? app.game.world()->pushCandidates() : std::vector<uint32_t>(); };
    app.loose.solid = [&app](uint32_t ref, const float player[3], float room) {
        if (bool done; app.extras.settle(ref, player, room, done)) return done;
        if (app.exterior.active()) return app.exterior.settle(ref, player, room);
        const int pi = placementOfRef(app, ref);
        return pi < 0 || app.loaded->collision.settle(app.loaded->scene, pi, player, room);
    };
    app.extras.onBatch = [&app](ExtraRefs::Batch& b, bool up) {
        if (!app.systemsUp) return;
        if (up) app.combat.addArea(&b.scene, &b.collision);
        else app.combat.removeArea(&b.scene);
    };
}

void connectGame(App& app) {
    connectExtras(app);
    app.game.setSaveDir(saveDir(app));
    app.game.worldspace = [&app](uint32_t w) { return app.exterior.worldspace(w); };
    app.game.onMovePlayer = [&app](uint32_t cellId, const std::string& cell, const float pos[3], float yaw, bool reload) {
        const f3::Record* rec = app.esm ? app.esm->byFormId(cellId) : nullptr;
        uint32_t world = rec ? app.esm->worldOf(*rec) : 0;
        std::memcpy(app.cine.pos, pos, sizeof(app.cine.pos));
        app.cine.yaw = yaw;
        app.cine.moved = true;
        auto later = [&] {
            app.move.wanted = true;
            app.move.world = world;
            app.move.cell = cell;
            std::memcpy(app.move.pos, pos, sizeof(app.move.pos));
            app.move.yaw = yaw;
            app.move.save = reload;
        };
        if (world) {
            if (app.exterior.active() && app.exterior.worldId() == world && !reload && !app.move.wanted) {
                // Lejos dentro del mismo mundo: ficha hasta que llegue la celda (andando no sale nunca)
                const int far = std::max(std::abs(f3::cellCoord(pos[0]) - f3::cellCoord(app.player[0])), std::abs(f3::cellCoord(pos[1]) - f3::cellCoord(app.player[1])));
                if (far > 1 && !app.exterior.ready(pos)) openLoading(app, world, false);
                std::memcpy(app.player, pos, sizeof(app.player));  // las celdas de alrededor se cargan solas
                app.playerYaw = -yaw;
                app.velZ = 0;
                app.headToPlayer = true;
            } else {
                later();
            }
            return;
        }
        bool same = !reload && !app.move.wanted && app.loaded && !app.exterior.active() &&
                    strcasecmp(app.loaded->scene.cellEditorId.c_str(), cell.c_str()) == 0;
        if (same && app.ready) {
            std::memcpy(app.player, pos, sizeof(app.player));
            float ground;
            if (app.loaded->collision.groundHeight(app.player[0], app.player[1], app.player[2] + 64, app.player[2] - 512, ground))
                app.player[2] = ground;
            app.playerYaw = -yaw;  // el juego gira en sentido horario; aquí, antihorario
            app.velZ = 0;
            app.headToPlayer = true;
            LOGI("partida: jugador a (%.0f, %.0f, %.0f) en %s", pos[0], pos[1], pos[2], cell.c_str());
        } else if (!cell.empty() && !same) {
            later();
        }
    };
    app.game.onMoveRef = [&app](uint32_t ref, const float pos[3], const float rot[3]) {
        // Algo suelto que ya no está donde lo puso el juego (se cogió o se apartó): su malla de choque sigue allí. Chocará donde
        // está ahora en cuanto se le pueda poner sin encerrar al jugador
        if (app.loose.grabbable(ref) && !app.loose.moving(ref)) app.loose.unsolid(ref), app.loose.settleLater(ref);
        if (app.extras.moveRef(ref, pos, rot)) return;
        if (app.exterior.active()) {
            if (!app.exterior.moveRef(ref, pos, rot)) app.extras.want(ref);
            return;
        }
        int pi = placementOfRef(app, ref);
        if (pi < 0) {
            app.extras.want(ref);
            return;
        }
        f3::CellScene& sc = app.loaded->scene;
        f3::Placement& p = sc.placements[size_t(pi)];
        float to[3] = {pos[0], pos[1], pos[2]};
        if (p.actor && !p.anchored) {
            f3::GameWorld* w = app.game.world();
            const float ground = f3::actorFloor(pos, w && w->sitting(ref), 40, 300, [&app](float x, float y, float top, float bottom, float& z) {
                return app.loaded->collision.groundHeight(x, y, top, bottom, z, false);
            });
            // Subir al suelo de encima solo al andar (escalones). Al ponerlo en un marcador (MoveTo, o recolocarlo
            // donde ya está) se respeta la altura del marcador: la madre del parto se subía al pie de la camilla y
            // flotaba sobre ella con la animación de tumbada
            const float dx = pos[0] - p.m[12], dy = pos[1] - p.m[13], moved = std::sqrt(dx * dx + dy * dy);
            const bool walking = moved > 0.5f && moved < 64.0f;
            if (ground <= pos[2] || walking) to[2] = ground;
            if (app.systemsUp && !(w && w->sitting(ref))) to[2] = app.combat.combat()->waterLine(ref, to);
        }
        f3::movePlacement(p, to, rot);
        app.loaded->collision.setActors(sc);
    };
    app.game.onPlayGroup = [&app](uint32_t ref, int group, float since) {
        float d = app.extras.playGroup(ref, group, since);
        if (d >= 0) return d;
        if (app.exterior.active()) return app.exterior.playGroup(ref, group, since);
        int pi = placementOfRef(app, ref);
        return pi < 0 ? -1.0f : app.doorAnim.playGroup(app.loaded->scene, pi, group, since, &app.loaded->collision);
    };
    app.game.onPlayAnim = [&app](uint32_t ref, const std::string& idle) {
        if (ref != 0x14) return app.idles.play(ref, idle, app.animTime);
        if (idle.empty()) {
            app.idles.forget(ref);
            return 0.0f;
        }
        float d = app.idles.play(ref, idle, app.animTime);
        LOGI("partida: cámara %s (%.1f s)", idle.c_str(), d);
        return d;
    };
    app.game.onAnimSince = [&app](uint32_t ref, float s) { app.idles.since(ref, s); };
    app.game.onRoomToWalk = [&app](const float pos[3]) {
        return app.exterior.active() || !app.ready || !app.loaded || app.loaded->collision.roomToWalk(pos);
    };
    app.game.onMagicShader = [&app](uint32_t ref, uint32_t shader, bool on, float seconds) {
        fxgl::Magic& m = fxgl::Magic::get();
        m.data = app.gameData;
        if (on) m.playing.play(*app.esm, ref, shader, seconds);
        else m.playing.stop(ref, shader);
    };
    app.game.onRestGroup = [&app](uint32_t base) { return app.gameData ? f3::modelRestGroup(*app.esm, *app.gameData, base) : -1; };
    app.game.onFurnitureMarks = [&app](uint32_t base, std::vector<f3::FurnitureMarker>& out) {
        return app.gameData && f3::furnitureMarks(*app.esm, *app.gameData, base, out);
    };
    app.game.onSit = [&app](uint32_t ref, f3::SitPhase phase, const f3::SeatClips& clips) {
        if (ref != 0x14) return app.idles.sit(ref, phase, clips, app.animTime);
        app.sittingDown = phase != f3::SitPhase::kNone;
        app.standArmed = false;
        app.standHold = 0;
        app.seatKf = app.sittingDown ? clips.pose : "";
        app.seatPlace = app.sittingDown;
        if (app.sittingDown) {
            app.player[2] = app.cine.pos[2];  // el suelo bajo el asiento (onMovePlayer lo ha subido a lo que pisa)
            app.velZ = 0;
        }
        return 0.0f;
    };
    app.game.onPlayVideo = [&app](const std::string& file, std::function<void()> done) {
        const int fd = javaOpen(app, ("Video/" + file).c_str());
        if (fd < 0) {
            LOGE("vídeo: no está Video/%s", file.c_str());
            return false;
        }
        LOGI("vídeo: Video/%s", file.c_str());
        return app.video.start(fd, std::move(done));
    };
    app.game.onImageEffect = [&app](uint32_t imad, bool on) {
        app.effects.erase(std::remove_if(app.effects.begin(), app.effects.end(), [&](const App::Effect& e) { return e.imad == imad; }),
                          app.effects.end());
        App::Effect e{imad, app.animTime, {}};
        if (on && app.esm && f3::loadImageEffect(*app.esm, imad, e.fx)) app.effects.push_back(std::move(e));
    };
    app.game.onPortsPage = [&app] { javaBool(app, "openPorts"); };
    app.game.onCoffeePage = [&app] { javaBool(app, "openCoffee"); };
    f3::programVersion() = F3_VERSION;
    app.game.onPlaced = [&app](uint32_t ref) { app.extras.want(ref); };
    // SetCellImageSpace (y al cargar la partida): la imagen con la que se ve esa celda desde ahora
    app.game.onCellImageSpace = [&app](uint32_t cell, uint32_t imgs) {
        const f3::Record* r = app.esm ? app.esm->byFormId(cell) : nullptr;
        if (!r) return;
        std::string id = app.esm->editorId(*r);
        for (char& c : id) c = char(std::tolower(uint8_t(c)));
        app.cellImageSpace[id] = imgs;
        app.gradeImgs = ~0u;  // se vuelve a mirar
    };
    // TriggerLODApocalypse: los bloques lejanos de Megatón, destruidos (se vuelven a montar)
    app.game.onLodApocalypse = [&app] { app.exterior.lodApocalypse(); };
    app.game.onMusic = [&app](uint32_t musc) { f3a::scriptMusic(app.esm, musc); };
    // Fin de la historia: a la pantalla de inicio (desde ahí, Partida nueva o Continuar)
    app.game.onExit = [&app] { javaBool(app, "backToMenu"); };
    app.game.onSetOpenState = [&app](uint32_t ref, bool open, bool instant) {
        if (app.extras.openRef(ref, open, instant)) return;
        if (app.exterior.active()) {
            app.exterior.openRef(ref, open, instant);
            return;
        }
        if (!app.loaded) return;
        for (f3::Door& d : app.loaded->scene.doors)
            if (d.refId == ref) {
                if (!d.teleport) setDoorOpen(app, d, open, instant);
                return;
            }
        // No es una puerta: si su modelo no trae la animación, abierta = se quita de en medio (ni se pinta ni choca)
        int pi = placementOfRef(app, ref);
        if (pi < 0) return;
        const bool moves = app.doorAnim.setOpen(app.loaded->scene, app.loaded->collision, pi, open, instant);
        LOGI("partida: %08X %s%s", ref, open ? "abierta" : "cerrada", moves ? "" : " (sin animación)");
    };
    app.game.onDoorMoving = [&app](uint32_t ref) {
        if (app.extras.doorMoving(ref)) return true;
        if (app.exterior.active()) return app.exterior.doorMoving(ref);
        const int pi = placementOfRef(app, ref);
        return pi >= 0 && app.doorAnim.swinging(pi);
    };
    app.game.onPlayerScale = [&app](float scale, bool toddler) {
        app.playerScale = std::clamp(scale, 0.2f, 1.5f);
        app.toddler = toddler;
        LOGI("partida: jugador a escala %.2f%s", scale, toddler ? ", de bebé" : "");
    };
    // Una partida, nueva o cargada, empieza andando o corriendo, como se dejó
    app.game.onLoaded = [&app] { app.clicks.start(app.options.running), app.heavySaid = false; };
    app.game.onWorldCreated = [&app](f3::GameWorld& w) {
        app.clicks.start(app.options.running), app.heavySaid = false;
        if (app.character) app.character->attachQuests(&w.questDb(), &w.objectivesShown(), &w.objectivesDone());
    };
    app.game.onPlayerAge = [&app](bool child) {
        if (app.character) app.character->setPlayerYoung(child);
    };
    app.game.onPlayerSex = [&app](bool female) {
        if (app.character) app.character->setPlayerFemale(female);
    };
    app.game.onPlayerYoung = [&app](bool young) {
        if (app.character) app.character->setPlayerYoung(young);
    };
    app.game.onFacesChanged = [] { LOGI("partida: caras cambiadas (se verán al volver a cargar la celda)"); };
    app.game.onEnableRef = [&app](uint32_t ref, bool on) {
        if (app.extras.enableRef(ref, on)) return;
        if (app.exterior.active()) {
            if (!app.exterior.enableRef(ref, on) && on) app.extras.want(ref);
            return;
        }
        int pi = placementOfRef(app, ref);
        if (pi < 0) {
            if (on) app.extras.want(ref);
            return;
        }
        f3::showObject(app.loaded->scene, app.loaded->collision, pi, on);
    };
    app.game.onSetLook = [&app](uint32_t ref, int look, float since) {
        if (app.extras.setLook(ref, look, since)) return;
        if (app.exterior.active()) { app.exterior.setLook(ref, look, since); return; }
        const int pi = placementOfRef(app, ref);
        if (pi >= 0) f3::setObjectLook(app.loaded->scene, app.loaded->collision, app.doorAnim, pi, look, since);
    };
}

// Hace el cambio de celda que ha pedido la partida
void applyMove(App& app) {
    if (!app.move.wanted || !app.esm || !app.gameData) return;
    app.move.wanted = false;
    float pos[3];
    std::memcpy(pos, app.move.pos, sizeof(pos));
    if (app.move.world) enterExterior(app, app.move.world, "", pos, app.move.yaw, false);
    else changeCell(app, std::string(app.move.cell), pos, app.move.yaw);
}

// Cada 10 s, al fichero de la sesión (y a logcat). Sin reservar memoria: va en el hilo de pintar
void noteSession(App& app, XrTime display, XrDuration period, double cpuMs) {
    App::SessionPerf& P = app.sessionPerf;
    App::Metrics& M = app.metrics;
    const double now = double(display) * 1e-9;
    if (P.start == 0) P.start = now;
    app.thermal.note(now);
    if (app.perf.lastDisplay) {
        const double ms = double(display - app.perf.lastDisplay) * 1e-6;
        P.intervalMs += ms;
        P.worstMs = std::max(P.worstMs, ms);
        const bool half = f3x::SpaceWarp::get().on();  // se pinta uno de cada dos
        P.late += ms > double(period) * (half ? 2.5e-6 : 1.5e-6);
        P.halved += half;
        ++P.frames;
    }
    P.cpuMs += cpuMs;
    P.maxCpuMs = std::max(P.maxCpuMs, cpuMs);
    if (now >= M.next) {
        M.next = now + 1;
        for (size_t i = 0; M.on && i < M.count; ++i) {
            App::Metrics::Counter& c = M.counters[i];
            XrPerformanceMetricsCounterMETA v{XR_TYPE_PERFORMANCE_METRICS_COUNTER_META};
            if (XR_FAILED(M.query(app.session, c.path, &v))) continue;
            double x = 0;
            if (v.counterFlags & XR_PERFORMANCE_METRICS_COUNTER_FLOAT_VALUE_VALID_BIT_META) x = v.floatValue;
            else if (v.counterFlags & XR_PERFORMANCE_METRICS_COUNTER_UINT_VALUE_VALID_BIT_META) x = v.uintValue;
            else continue;
            c.sum += x, c.max = std::max(c.max, x), ++c.n;
        }
        // Los errores de OpenGL se quedan apuntados hasta que alguien los lee
        for (int i = 0; i < 4; ++i) {
            const GLenum e = glGetError();
            if (e == GL_NO_ERROR) break;
            LOGE("OpenGL: error 0x%04x", e);
        }
    }
    if (now - P.start < 10 || P.frames < 2) return;
    int actors = 0, alive = 0, fighting = 0;
    if (app.systemsUp && app.combat.combat())
        for (const f3::Combatant& c : app.combat.combat()->combatants()) {
            ++actors;
            if (c.off || c.state == f3::Combatant::kDead) continue;
            ++alive;
            fighting += c.state != f3::Combatant::kIdle && c.state != f3::Combatant::kDown;
        }
    char more[256] = "";
    int at = 0;
    for (size_t i = 0; i < M.count; ++i) {
        App::Metrics::Counter& c = M.counters[i];
        if (c.n && at < int(sizeof more) - 1)
            at += std::snprintf(more + at, sizeof more - size_t(at), ", %s %.1f/%.1f", c.label, c.sum / c.n, c.max);
        c.sum = c.max = 0, c.n = 0;
    }
    LOGI("sesión: %.1f fps, peor fotograma %.0f ms, %d tardíos de %d, CPU %.1f/%.1f ms%s, %d partículas, %d personajes (%d vivos, %d peleando)",
         1000.0 * P.frames / P.intervalMs, P.worstMs, P.late, P.frames, P.cpuMs / P.frames, P.maxCpuMs, more, app.fxFrame.particles,
         actors, alive, fighting);
    const double n = P.frames;
    const int passes = f3x::Stereo::get().passes();
    LOGI("partes, ms: partida %.1f, posturas %.1f, paredes %.1f, pintar %.1f/%.1f, esperar a la gráfica %.1f/%.1f; por ojo, %.0f/%ld objetos y %.0f tapados; %.1f personajes posados, %d con SpaceWarp; suavizado %dx, resolución %.0f%% (mín. %.0f%%); en (%.0f, %.0f, %.0f)",
         P.simMs / n, P.poseMs / n, P.coverMs / n, P.drawMs / n, P.maxDrawMs, P.waitMs / n, P.maxWaitMs, P.drawn / (passes * n),
         P.maxDrawn / passes, P.covered / (passes * n), P.posed / n, P.halved, app.samples, 100 * double(app.scaleSum) / std::max(1, app.scaleFrames), 100 * double(app.scaleMin), app.player[0], app.player[1], app.player[2]);
    P = App::SessionPerf{};
    app.scaleSum = 0, app.scaleMin = 1, app.scaleFrames = 0;
    P.start = now;
}

void notePerf(App& app, XrTime display, double cpuMs) {
    App::Perf& P = app.perf;
    if (P.lastDisplay) P.intervalMs += double(display - P.lastDisplay) * 1e-6;
    P.lastDisplay = display;
    P.cpuMs += cpuMs;
    P.maxCpuMs = std::max(P.maxCpuMs, cpuMs);
    ++P.frames;
    double now = double(display) * 1e-9;
    if (P.windowStart == 0) P.windowStart = now;
    if (now - P.windowStart < 5.0 || P.frames < 2) return;
    F3LOG_ONLY("rendimiento: %.1f fps, CPU %.1f ms (máx. %.1f), por ojo %ld pintadas y %ld descartadas, foveación %s",
         1000.0 / (P.intervalMs / (P.frames - 1)), P.cpuMs / P.frames, P.maxCpuMs, P.drawn / (f3x::Stereo::get().passes() * P.frames),
         P.culled / (f3x::Stereo::get().passes() * P.frames), app.foveation ? "sí" : "no");
    P = App::Perf{};
    P.lastDisplay = display;
    P.windowStart = now;
}

// Si las paredes de la celda tapan una colocación de esta escena, vista desde donde se ha empezado (occlusion.begin)
bool behindWalls(App& app, const f3::CellScene& scene, const f3::DoorAnimator& doors, const f3::SceneFx& fx, int i) {
    if (!app.ready || !app.loaded || !app.loaded->occlusion.on()) return false;
    f3::Occlusion& cover = app.loaded->occlusion;
    const f3::Placement& p = scene.placements[size_t(i)];
    return &scene == &app.loaded->scene ? cover.hides(scene, i, doors.shapeDeltas(i) || fx.shapes(i))
                                        : cover.hidesSphere(p.refId, p.center, p.radius * 1.2f + 20.0f);
}

// Mira lo que se ve de una escena, sin pintarla: lo visto se sigue pintando un rato (world/occlusion.h, kKeep)
void noteSeen(App& app, const f3::CellScene& scene, const f3::DoorAnimator& doors, const f3::SceneFx& fx, const f3x::EyesFrustum& fr) {
    for (size_t i = 0; i < scene.placements.size(); ++i) {
        const f3::Placement& p = scene.placements[i];
        if (!p.hidden && p.radius > 0 && fr.sphere(p.center, p.radius * 1.2f + 20.0f)) behindWalls(app, scene, doors, fx, int(i));
    }
}

const f3::DoorAnimator kStillDoors;  // para las escenas que no tienen puertas
const f3::SceneFx kNoFx;                // y las que no tienen efectos

// Qué parte de la imagen se pinta en este fotograma, según lo que tarda la gráfica (world/render_scale.h)
float chooseScale(App& app, const XrFrameState& fs, bool half, bool world) {
    App::Metrics& M = app.metrics;
    const double now = double(fs.predictedDisplayTime) * 1e-9;
    f3::RenderScale& R = app.renderScale;
    const double period = double(fs.predictedDisplayPeriod) * 1e-6;
    const float budget = f3::frameBudget(period, half);
    if (static float said = 0; world && std::fabs(budget - said) > 0.5f) {
        said = budget;
        LOGI("resolución: la gráfica tiene %.1f ms por fotograma (periodo que dan las gafas: %.1f)", budget, period);
    }
    const std::pair<const void*, uint32_t> place = app.exterior.active() ? std::pair<const void*, uint32_t>{nullptr, app.exterior.worldId()} : std::pair<const void*, uint32_t>{app.loaded.get(), 0};
    if (world && std::exchange(app.scalePlace, place) != place) R.arrive();
    if (!half) R.setLeast(f3::RenderScale::kMin);
    else if (app.smaller.empty()) R.setLeast(f3::RenderScale::kMinWarp);
    else R.setLeast(f3::RenderScale::kMinWhole, f3::RenderScale::kWholeSteps);
    if (const int n = Thermal::reads(); n != app.heatRead) {
        app.heatRead = n;
        if (app.heat.update(now, Thermal::used(), Thermal::warning()))
            LOGI("resolución: las gafas al %.0f %% de su límite de calor (aviso %d), como mucho al %.0f %%", 100 * double(Thermal::used()), Thermal::warning().load(), 100 * double(app.heat.most()));
        R.setMost(app.heat.most());
    }
    if ((app.activeRenderMode == f3::GameOptions::Custom && !app.options.dynamicResolution) || !M.on || M.gpu < 0) {
        R.reset();
    } else if (app.farTest.on()) {  // ni la resolución ni el nivel de la gráfica cambian mientras se mide
        XrPerformanceMetricsCounterMETA v{XR_TYPE_PERFORMANCE_METRICS_COUNTER_META};
        if (half && world && XR_SUCCEEDED(M.query(app.session, M.counters[size_t(M.gpu)].path, &v)) &&
            (v.counterFlags & XR_PERFORMANCE_METRICS_COUNTER_FLOAT_VALUE_VALID_BIT_META)) app.farTest.sample(v.floatValue, gpuMhz());
    } else if (world && R.due(now)) {  // cargando o en el título no dice nada de cómo va el juego
        XrPerformanceMetricsCounterMETA v{XR_TYPE_PERFORMANCE_METRICS_COUNTER_META};
        float ms = 0;
        if (XR_SUCCEEDED(M.query(app.session, M.counters[size_t(M.gpu)].path, &v)) &&
            (v.counterFlags & XR_PERFORMANCE_METRICS_COUNTER_FLOAT_VALUE_VALID_BIT_META)) ms = v.floatValue;
        R.update(now, ms, budget, gpuMhz(), app.rate.high ? f3::RenderScale::kClockHigh : f3::RenderScale::kClockLow);
        if (app.rate.follow(now, R.load()))
            LOGI("pantalla: la gráfica va al %.0f %%, nivel %s pedido (%d)", 100 * double(R.load()), app.rate.high ? "alto" : "moderado", int(app.rate.gpu));
    }
    const float scale = half && app.fixedScale > 0 && !app.smaller.empty() ? app.fixedScale : R.value();
    ++app.scaleFrames, app.scaleSum += scale, app.scaleMin = std::min(app.scaleMin, scale);
    return scale;
}

// Pinta una escena (la celda interior o una tanda de referencias sueltas) para los ojos de esta pasada. light: de dónde salen la luz
// ambiente, la del sol y la niebla.
void drawScene(App& app, const f3::CellScene& scene, const f3::CellScene& light,
               const std::vector<std::vector<GpuShape>>& models, const std::vector<GLuint>& textures,
               const std::vector<std::vector<std::vector<float>>>& palettes, const f3::DoorAnimator& doors, const f3::SceneFx& fx,
               const Mat4& vp, const float eye[3]) {
    glEnable(GL_DEPTH_TEST);
    glFrontFace(GL_CCW);  // el 99,7 % de los triángulos de Fallout 3 van en sentido antihorario
    glCullFace(GL_BACK);
    glUseProgram(app.program);
    glUniform1i(app.uTex, 0);
    glUniform1i(app.uGlow, 1);
    glActiveTexture(GL_TEXTURE0);
    app.mirrorUniforms.begin();
    const f3x::EyesFrustum fr = f3x::Stereo::get().frustum(vp.m);
    const auto& placements = scene.placements;
    glUniform3fv(app.uAmbient, 1, light.ambientG);
    glUniform3fv(app.uDirColor, 1, light.directionalG);
    glUniform3fv(app.uDirVec, 1, light.directionalDir);
    glUniform3fv(app.uEye, 1, eye);
    glUniform3fv(app.uFogColor, 1, light.fogColor);
    glUniform3f(app.uFog, light.fogNear, light.fogFar, light.fogPower);
    setImageSpace(app);
    setLamp(app);
    app.spotUniforms.begin(light, fr, app.fxTime);
    // Opacos; macizos con mezcla (armarios, rejillas: escriben profundidad, de lejos a cerca); pelo, en dos pasos (el núcleo, que escribe profundidad para que los haces de luz de detrás no lo borren, y
    // los bordes, que solo se mezclan); y transparentes (brillos, cristales, conos de luz) con la mezcla de cada modelo y
    // sin escribir profundidad.
    enum { kOpaque, kCut, kCore, kEdge, kBlend, kPasses };
    auto inPass = [](const GpuShape& g, int pass) {
        return g.hair ? pass == kCore || pass == kEdge : pass == (g.cut ? kCut : g.blend ? kBlend : kOpaque);
    };
    f3x::SpaceWarp& warp = f3x::SpaceWarp::get();
    auto& lists = app.drawLists;
    lists.begin(models.size());
    for (size_t i = 0; i < placements.size(); ++i) {
        const f3::Placement& p = placements[i];
        if (p.hidden) continue;
        if (p.radius > 0) {
            if (!fr.sphere(p.center, p.radius * 1.2f + 20.0f)) {
                ++app.perf.culled;
                continue;
            }
            if (behindWalls(app, scene, doors, fx, int(i))) {
                ++app.sessionPerf.covered;
                continue;
            }
        }
        ++app.perf.drawn, ++app.sessionPerf.drawn;
        lists.add(i, size_t(p.model), models[size_t(p.model)]);
    }
    auto far2 = [&](size_t i) {
        const float* c = placements[i].center;
        return (c[0] - eye[0]) * (c[0] - eye[0]) + (c[1] - eye[1]) * (c[1] - eye[1]) + (c[2] - eye[2]) * (c[2] - eye[2]);
    };
    std::sort(lists.cut.begin(), lists.cut.end(), [&](size_t a, size_t b) { return far2(a) > far2(b); });
    // Lo transparente no escribe profundidad: si lo de detrás va después, se ve a través de lo de delante. Las sombras pintadas,
    // antes que nada
    auto& sorted = app.blendOrder;
    sorted.clear();
    for (size_t i : lists.blend) {
        const auto& shapes = models[size_t(placements[i].model)];
        const bool painted = std::all_of(shapes.begin(), shapes.end(), [](const GpuShape& g) { return !g.blend || g.cut || g.hair || g.painted || g.alone; });
        bool rest = false;
        for (const GpuShape& g : shapes) {
            if (g.alone) sorted.push_back({f3::glassFar2(g.center, placements[i].m, eye), i, g.shape});
            else rest = rest || (g.blend && !g.cut && !g.hair);
        }
        if (rest) sorted.push_back({painted ? 1e30f : far2(i), i, -1});
    }
    std::stable_sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.far > b.far; });
    lists.blend.clear();
    for (const auto& b : sorted) lists.blend.push_back(b.place);
    fxgl::DepthNudge nudge;
    for (int pass = 0; pass < kPasses; ++pass) {
        const bool hairPass = pass == kCore || pass == kEdge;
        if (pass != kOpaque) glEnable(GL_BLEND);
        if (pass == kBlend && app.loaded && &scene == &app.loaded->scene) {  // antes que lo transparente, que casi siempre está por encima
            nudge.decal(false);
            const f3::BurstFx* bursts = app.bursts.bursts();
            const fxgl::IndoorWater::Look look{app.imgCine, app.imgGrade, app.gradeCell.empty() ? 1.0f : app.exposure.gain, app.fxTime,
                                               app.pipSpotOn ? &app.pipSpot : nullptr, bursts ? &bursts->lights() : nullptr};
            app.indoorWater.draw(scene, vp.m, eye, fr, look, [&](int i) { return behindWalls(app, scene, doors, fx, i); });
            glUseProgram(app.program);
        }
        glDepthMask(pass == kOpaque || pass == kCut || pass == kCore ? GL_TRUE : GL_FALSE);
        glUniform1f(app.uAlphaTop, pass == kEdge ? f3::kHairCore : 0.0f);
        const auto& indices = hairPass ? lists.hair : (pass == kOpaque ? lists.opaque : pass == kCut ? lists.cut : lists.blend);
        for (size_t turn = 0; turn < indices.size(); ++turn) {
            const f3::Placement& p = placements[indices[turn]];
            const int only = pass == kBlend ? sorted[turn].shape : -1;
            const auto& shapes = models[size_t(p.model)];
            Mat4 model = fromArray(p.m);
            Mat4 mvp = vp * model;
            glUniformMatrix4fv(app.uMvp, 1, GL_FALSE, mvp.m);
            glUniformMatrix4fv(app.uModel, 1, GL_FALSE, model.m);
            float lpos[8 * 3], lcol[8 * 3], lrad[8];
            for (int i = 0; i < p.lightCount; ++i) {
                const f3::PointLight& L = scene.lights[size_t(p.lights[i])];
                std::memcpy(&lpos[i * 3], L.pos, 12);
                const float level = f3::lightLevel(L, app.fxTime);
                for (int k = 0; k < 3; ++k) lcol[i * 3 + k] = L.colorG[k] * level;
                lrad[i] = L.radius;
            }
            const f3::BurstFx* bursts = app.bursts.bursts();
            const int nl = bursts ? addFlashes(bursts->lights(), p.center, p.radius, p.lightCount, lpos, lcol, lrad) : p.lightCount;
            glUniform1i(app.uLightCount, nl);
            if (nl > 0) {
                glUniform3fv(app.uLightPos, nl, lpos);
                glUniform3fv(app.uLightColor, nl, lcol);
                glUniform1fv(app.uLightRadius, nl, lrad);
            }
            app.magicUniforms.set(p.refId);
            const float lampReach = p.radius > 0 ? p.radius : 1e5f;  // sin medida, por si acaso
            app.lampUniforms.at(p.center, lampReach);
            app.spotUniforms.at(p.center, lampReach);
            const float ex = p.center[0] - eye[0], ey = p.center[1] - eye[1], ez = p.center[2] - eye[2], reach = f3::kReliefFar + p.radius;
            const bool bumps = p.radius <= 0 || ex * ex + ey * ey + ez * ez < reach * reach;
            const float close = f3::kDetailFar + p.radius;
            const bool fine = !p.actor && ex * ex + ey * ey + ez * ez < close * close;
            const auto* pals = &p - placements.data() < ptrdiff_t(palettes.size())
                                   ? &palettes[size_t(&p - placements.data())] : nullptr;
            // Puerta abriéndose o abierta: cada pieza con su propia matriz
            const std::vector<f3::NifXform>* deltas = doors.shapeDeltas(int(&p - placements.data()));
            const std::vector<f3::FxShapeState>* states = fx.shapes(int(&p - placements.data()));
            // SpaceWarp: lo que se mueve por su cuenta, apuntado al pintarlo (lo transparente no cuenta)
            const bool track = warp.recording() && (pass == kOpaque || pass == kCut || pass == kCore);
            const float* was = track ? warp.moved(f3x::warpKey(&scene, size_t(&p - placements.data()), -1), p.m) : nullptr;
            for (const GpuShape& g : shapes) {
                if (!inPass(g, pass) || (pass == kBlend && (only >= 0 ? g.shape != only : g.alone))) continue;
                const f3::FxShapeState* st = states && size_t(g.shape) < states->size() ? &(*states)[size_t(g.shape)] : nullptr;
                if (st && st->hidden) continue;
                app.fxUniforms.set(g.fx, st);
                const f3::NifXform* delta = deltas && size_t(g.shape) < deltas->size() ? &(*deltas)[size_t(g.shape)]
                                            : st && st->moved ? &st->delta : nullptr;
                Mat4 pm = model;
                if (delta) {
                    pm = model * xformMatrix(*delta);
                    Mat4 pmvp = vp * pm;
                    glUniformMatrix4fv(app.uMvp, 1, GL_FALSE, pmvp.m);
                    glUniformMatrix4fv(app.uModel, 1, GL_FALSE, pm.m);
                }
                const std::vector<float>* rows =
                    g.skinned && pals && size_t(g.shape) < pals->size() ? &(*pals)[size_t(g.shape)] : nullptr;
                if (rows && !rows->empty()) {
                    glUniform1i(app.uSkinned, 1);
                    f3x::BoneBuffer::get().set(*rows);
                } else {
                    glUniform1i(app.uSkinned, 0);
                }
                GLuint tex = g.texture >= 0 ? textures[size_t(g.texture)] : 0;
                const bool posed = rows && !rows->empty();
                if (track && (posed || delta || was))
                    warp.addWorld(f3x::warpKey(&scene, size_t(&p - placements.data()), g.shape), g.vao, g.count,
                                  delta ? (model * xformMatrix(*delta)).m : p.m, posed ? rows : nullptr, g.doubleSided, delta ? nullptr : was, tex,
                                  pass == kCore ? std::max(g.alphaRef, f3::kHairCore) : g.alphaRef);
                glUniform1i(app.uHasTex, tex ? 1 : 0);
                glUniform1i(app.uUnlit, g.unlit ? 1 : 0);
                glUniform1f(app.uAlphaRef, pass == kCore ? std::max(g.alphaRef, f3::kHairCore) : hairPass ? std::max(g.alphaRef, 0.004f) : g.alphaRef);
                glUniform1f(app.uMatAlpha, st ? st->alpha : g.matAlpha);
                glUniform3fv(app.uEmissive, 1, emissiveScaled(app, st && st->colored ? st->color : g.emissive).data());
                useMaps(app, g, textures, bumps, fine);
                if (g.doubleSided && !g.glass) glDisable(GL_CULL_FACE);
                else glEnable(GL_CULL_FACE);
                nudge.decal(g.decal);
                if (pass != kOpaque) glBlendFunc(g.src, g.dst);
                glUniform1i(app.uAdditive, fxgl::blendKind(g.blend, g.dst));
                glBindTexture(GL_TEXTURE_2D, tex);
                glBindVertexArray(g.vao);
                fxgl::drawGlass(g.count, g.glass, g.parts, pm.m, eye);
            }
        }
    }
    glUniform1f(app.uAlphaTop, 0);
    app.fxUniforms.reset(), app.magicUniforms.none();  // el cuerpo y las armas usan el mismo programa
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glBindVertexArray(0);
}

void drawVertibird(App& app, const Mat4& vp, const float eye[3], bool inner, bool outer) {
    if (!app.exterior.active() || (app.exterior.worldId() != app.vertibird.world && app.vertibird.others.empty())) return;
    app.vertibird.draw([&](const f3::Vertibird& c) -> const f3::CellScene& { return craftLight(app, c); }, inner, outer, [&](const f3::CellScene& scene, const f3::CellScene& light, const std::vector<std::vector<GpuShape>>& models, const std::vector<GLuint>& textures) {
        drawScene(app, scene, light, models, textures, {}, kStillDoors, kNoFx, vp, eye);
    });
}

// Partículas, haces y piezas que se mueven solas: una vez por fotograma, vistas desde entre los dos ojos
// La linterna del Pip-Boy: sale de la mano izquierda, hacia donde apunta su mando (que es el derecho en espejo, HandAim). Sin
// mando, de la muñeca hacia donde se mira
bool hasHelmetLamp(f3::CharacterSystem& character) {
    for (const auto& entry : character.playerInventory().items()) {
        if (!entry.equipped) continue;
        const auto* item = character.items().item(entry.form);
        if (item && item->powerArmor && (item->slots & (0x1 | 0x400))) return true;
    }
    return false;
}

void aimPipLight(App& app, const float look[3], bool helmet) {
    float at[3], dir[3];
    const auto& hand = app.rawHand[0];
    if (helmet) {
        for (int i = 0; i < 3; ++i) at[i] = app.pipLamp.pos[i] + look[i] * 8 * app.playerScale, dir[i] = look[i];
    } else if (hand.valid) {
        const float* a = app.handAim.dir;
        for (int i = 0; i < 3; ++i) dir[i] = -hand.rot[i * 3] * a[0] + hand.rot[i * 3 + 1] * a[1] + hand.rot[i * 3 + 2] * a[2];
        for (int i = 0; i < 3; ++i) at[i] = hand.pos[i] + dir[i] * 12;  // por delante de los dedos, que si no se los come la luz
    } else {
        std::memcpy(at, app.pipLampAt, sizeof at), std::memcpy(dir, look, sizeof dir);
    }
    app.pipSpot = f3::pipBoySpot(app.pipLamp, at, dir);
}

// Sombras del suelo y resplandores (modo Quality), con lo que se acaba de mover
void updateSoft(App& app, const f3::FxView& v) {
    const bool out = app.exterior.active();
    if (!out && !(app.ready && app.loaded)) return;
    const f3::SkyState* sky = out ? &app.exterior.sky().state() : nullptr;
    const float gain = out ? f3::Halos::daylight(*sky) : app.emissiveMult;
    if (out && !app.exterior.onPose) {
        app.exterior.onDrop = [&app](const f3::CellScene& sc) { app.soft.forget(sc); };
        app.exterior.onPose = [&app](const f3::CellScene& sc, int pi, const f3::NifModel& s, const std::vector<f3::NifXform>& w) { if (fxgl::relief) app.soft.shadows.pose(sc, pi, s, w); };
    }
    app.soft.begin(v, sky);
    app.soft.shadows.sunAt = nullptr;
    app.soft.shadows.land = nullptr;
    if (out) app.soft.shadows.land = [&app](float x, float y, float& z) { return app.exterior.terrainHeight(x, y, z); };
    if (out && app.exterior.sunReady()) app.soft.shadows.sunAt = [&app](const float at[3]) { return app.exterior.sunAt(at); };
    if (out) app.exterior.eachScene([&](const f3::CellScene& sc, const f3::SceneFx& fx) { app.soft.add(sc, fx, gain); });
    else app.soft.add(app.loaded->scene, app.fx, gain);
    for (auto& b : app.extras.batches()) app.soft.add(b->scene, b->fx, gain);
    if (app.onGround && !app.swim.swimming && !app.bulletOn) {  // la del propio cuerpo
        const float feet[3] = {v.eye[0], v.eye[1], app.stepEase.feet(app.player[2])};
        app.soft.shadows.blob(feet, 26);
    }
    app.soft.finish(
        [&](float x, float y, float top, float bottom, float& z) { return out ? app.exterior.groundHeight(x, y, top, bottom, z) : app.loaded->collision.groundHeight(x, y, top, bottom, z); },
        [&](const float from[3], const float dir[3], float far) {
            if (out) return app.exterior.raycast(from, dir, far);
            f3::CollisionWorld::RayHit hit;
            return app.loaded->collision.raycast(from, dir, far, hit) ? hit.t : -1.0f;
        });
    if (app.frame % 800 == 100) {
        LOGI("sombras: %d cosas y %d personajes; resplandores: %d de %d; %.2f ms de media y %.2f como mucho", app.soft.shadows.objects, app.soft.shadows.actors, app.soft.halos.shown,
             app.soft.halos.found, double(app.soft.mean()), double(app.soft.top()));
        app.soft.restart();
    }
}

void updateFx(App& app, const XrPosef& head, float dt) {
    f3::FxView v;
    stageToWorld(app, head.position, v.eye);
    float r[9];
    stageRotToWorld(app, head.orientation, r);
    for (int k = 0; k < 3; ++k) v.fwd[k] = -r[k * 3 + 2], v.side[k] = r[k * 3];
    v.dt = std::clamp(dt, 0.0f, 0.1f);
    v.time = app.fxTime += double(v.dt);
    fxgl::Magic::get().playing.update(v.dt);
    if (app.exterior.active()) std::memcpy(v.wind, app.exterior.sky().state().wind, sizeof(v.wind));
    app.fxFrame.begin(v);
    const f3::GameWorld* w = app.game.world();
    const float hour = app.exterior.active() ? app.exterior.hour() : w ? float(w->hour()) : 12.0f;
    auto region = [&](uint32_t id, float out[3]) { if (app.esm) app.regionLight.color(*app.esm, id, hour, out); };
    auto from = [](const std::vector<GLuint>& t) { return [&t](int i) { return size_t(i) < t.size() ? t[size_t(i)] : 0u; }; };
    if (app.systemsUp) {  // primero lo de los disparos: si se llega al tope de partículas, que no falte
        f3::CombatWorld& c = *app.combat.combat();
        const bool lamp = app.pipLight && app.pipLamp.radius > 0 && app.game.active() && app.character && app.character->pipBoyAvailable();
        const bool helmet = lamp && hasHelmetLamp(*app.character);
        std::memcpy(app.pipLamp.pos, helmet ? v.eye : app.pipLampAt, sizeof app.pipLamp.pos);
        if (helmet) app.pipLamp.pos[2] += 6 * app.playerScale;
        c.bursts().setLamp(lamp ? &app.pipLamp : nullptr);
        app.pipSpotOn = lamp;
        if (lamp) aimPipLight(app, v.fwd, helmet);
        app.exterior.setLamp(lamp ? &app.pipSpot : nullptr);
        c.bursts().update(v, app.fxFrame, from(app.bursts.textures));
        app.bursts.updateMarks(c.marks(), v, app.exterior.active() ? &app.exterior.lighting() : app.loaded ? &app.loaded->scene : nullptr);
        app.exterior.setFlashes(&c.bursts().lights());
    }
    if (app.exterior.active()) app.exterior.updateFx(v, app.fxFrame, region);
    else if (app.ready && app.loaded) app.fx.update(app.loaded->scene, v, app.fxFrame, from(app.textures), region);
    for (auto& b : app.extras.batches()) b->fx.update(b->scene, v, app.fxFrame, from(b->textures), region);
    app.fxFrame.finish();
    if (app.snow.enabled && app.exterior.active() && !app.swim.underwater && !placeLoading(app)) {
        if (!app.snowTexture) app.snowTexture = makeTexture(f3::NewYear::texture());
        const bool calm = !app.game.menuOpen() && !app.title.active() && !app.cine.on;
        if (app.snow.wantsToTell(v.dt, calm)) app.snow.announced = app.game.tellBox(f3::NewYear::kTitle, f3::NewYear::kText);
        const float day = std::clamp(app.exterior.sky().state().sunPos[2]*2.f,0.f,1.f);
        app.snow.draw(v, app.fxFrame, app.snowTexture, app.renderScale.load(), app.renderScale.value(),
                      [&app](float x, float y, float z1, float z0, float& z) { return app.exterior.groundHeight(x, y, z1, z0, z); }, day);
    }
    app.particles.upload(app.fxFrame);
    if (fxgl::relief) updateSoft(app, v);
    if (app.frame % 800 == 100)
        LOGI("efectos: %d partículas en %d sistemas y %zu lotes por ojo", app.fxFrame.particles, app.fxFrame.systems, app.fxFrame.batches.size());
}

void drawParticles(App& app, const Mat4& vp, const float eye[3]) {
    const bool ext = app.exterior.active();
    if (!ext && !(app.ready && app.loaded)) return;
    const f3::CellScene& light = ext ? app.exterior.lighting() : app.loaded->scene;
    fxgl::Particles::Look look{light.fogColor, light.fogNear, light.fogFar, light.fogPower};
    if (ext) {
        look.sky = &app.exterior.sky().state();
    } else {
        std::memcpy(look.cine, app.imgCine, sizeof(look.cine));
        std::memcpy(look.grade, app.imgGrade, sizeof(look.grade));
    }
    if (fxgl::relief) app.soft.drawShadows(vp.m, eye, look);
    if (app.systemsUp) {
        app.bursts.drawMarks(vp.m, eye, look);
        const f3::BurstFx& b = *app.bursts.bursts();
        drawScene(app, b.scene, light, app.bursts.models, app.bursts.textures, {}, kStillDoors, b.fx(), vp, eye);
    }
    if (fxgl::relief) app.soft.drawHalos(vp.m, eye, look);
    app.particles.draw(vp.m, eye, look);
}

double msSince(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
}

// Lo que se ve por la mira, si hay un ojo en ella. lens, right y up: dónde va luego la lente (drawLens). La cámara va en la
// línea del cañón, así que la cruz cae donde dará el tiro
bool renderScope(App& app, const float eyes[2][3], bool outside, float lens[3], float right[3], float up[3]) {
    const bool was = app.scopeOn;
    app.scopeOn = false;
    if (!app.options.scopes || !app.scopeAt.ok || !app.weaponShown || app.scopeWeapon != app.weaponModel || app.bulletOn || menuInFront(app) ||
        app.pip.open || app.combat.vatsActive()) return false;
    const f3::PlayerBody& b = *app.body;
    float muzzle[3], dir[3], grip[3], tip[3];
    app.weaponWorld.apply(app.scopeAt.lens, lens);
    f3::weaponPoints(b, app.weaponWorld, muzzle, dir, grip, tip);
    if (std::fabs(dir[2]) > 0.98f || !f3::atScope(eyes, lens, dir, 1, was)) return false;
    f3::weaponPoints(b, app.bodyState.weaponStill, muzzle, dir, grip, tip);
    float at[3], back = 0;
    for (int k = 0; k < 3; ++k) back += (muzzle[k] - lens[k]) * dir[k];
    for (int k = 0; k < 3; ++k) at[k] = muzzle[k] - dir[k] * std::max(back, 0.0f);
    const float flat = std::hypot(dir[0], dir[1]);
    right[0] = dir[1] / flat, right[1] = -dir[0] / flat, right[2] = 0;
    up[0] = right[1] * dir[2] - right[2] * dir[1], up[1] = right[2] * dir[0] - right[0] * dir[2], up[2] = right[0] * dir[1] - right[1] * dir[0];
    // En metros, como los ojos
    Mat4 v = Mat4::identity();
    for (int c = 0; c < 3; ++c) v.m[c * 4] = right[c] / kUnitsPerMeter, v.m[c * 4 + 1] = up[c] / kUnitsPerMeter, v.m[c * 4 + 2] = -dir[c] / kUnitsPerMeter;
    for (int r = 0; r < 3; ++r) v.m[12 + r] = -(v.m[r] * at[0] + v.m[4 + r] * at[1] + v.m[8 + r] * at[2]);
    const float half = f3::scopeFov(f3::scopeLens(app.scopeAt.radius), app.scopeZoom) * 0.5f;
    const Mat4 p = projection(XrFovf{-half, half, half, -half}, 0.6f, f3x::ExteriorView::kFarMeters);  // lo que hay junto al arma no se ve
    // Las dos capas, desde el mismo sitio
    const Mat4 same = Mat4::identity();
    float ps[2][16], vs[2][16], ats[2][3];
    for (int e = 0; e < 2; ++e) std::memcpy(ps[e], p.m, sizeof(ps[e])), std::memcpy(vs[e], same.m, sizeof(vs[e])), std::memcpy(ats[e], at, sizeof(ats[e]));
    float clear[3] = {0.02f, 0.02f, 0.02f};
    if (outside) std::memcpy(clear, app.exterior.skyColor(), sizeof(clear));
    if (!app.scope.bind(GLenum(app.swapchain.format), clear)) return false;
    f3x::Stereo::get().frame(ps, vs, ats);
    const Mat4 vp = p * v;
    const bool ext = app.exterior.active();
    if (ext) app.exterior.draw(vp.m, at);
    if (app.ready) drawScene(app, app.loaded->scene, app.loaded->scene, app.models, app.textures, app.palettes, app.doorAnim, app.fx, vp, at);
    if (app.ready || ext) {
        const f3::CellScene& light = ext ? app.exterior.lighting() : app.loaded->scene;
        for (auto& x : app.extras.batches()) drawScene(app, x->scene, light, x->models, x->textures, x->palettes, x->anim, x->fx, vp, at);
    }
    drawVertibird(app, vp, at, true, true);
    drawFriends(app, vp, at);
    drawHeld(app, vp, at);
    drawParticles(app, vp, at);
    app.combat.draw(vp.m, at);
    app.scope.finish();
    if (!was) LOGI("mira: un ojo en ella");
    return app.scopeOn = true;
}

void renderFrame(App& app) {
    XrFrameWaitInfo wi{XR_TYPE_FRAME_WAIT_INFO};
    XrFrameState fs{XR_TYPE_FRAME_STATE};
    if (XR_FAILED(xrWaitFrame(app.session, &wi, &fs))) return;
    auto cpuStart = std::chrono::steady_clock::now();
    XrFrameBeginInfo bi{XR_TYPE_FRAME_BEGIN_INFO};
    xrBeginFrame(app.session, &bi);
    // Si la gráfica va atrasada, las gafas paran aquí: es esperarla, no cosa de la partida
    const double begun = msSince(cpuStart);

    const bool onBullet = app.systemsUp && app.combat.combat()->bulletView().on;
    app.textDepth.begin(onBullet ? app.combat.combat()->bulletView().pos : app.eyeWorld);
    checkExteriorStart(app);
    app.snow.check(app.game.active() && app.exterior.active() && app.esm && app.snow.snowsIn(*app.esm, app.exterior.worldId()), std::time(nullptr));
    app.exterior.winterLight(app.snow.enabled);
    app.exterior.setWhale(app.game.active() && app.game.world() ? app.game.world()->whaleHere() : nullptr);
    if (app.exterior.active()) {
        app.exterior.fly(app.vertibird.craft.aboard, app.vertibird.craft.yaw, app.vertibird.craft.turning);
        app.exterior.update(app.player);  // pide celdas alrededor del jugador y sube un poco a la GPU
        // Sonido del exterior: el de la celda del jugador y sus regiones (solo se monta al cambiar de celda)
        f3a::enterExteriorCell(app.esm, app.exterior.cellFormId(f3::cellCoord(app.player[0]), f3::cellCoord(app.player[1])));
    }
    fxgl::Mirrors::get().pump(app.gameData);
    uploadSome(app);
    uploadBody(app);

    XrViewLocateInfo vli{XR_TYPE_VIEW_LOCATE_INFO};
    vli.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    vli.displayTime = fs.predictedDisplayTime;
    vli.space = app.space;
    XrViewState vs{XR_TYPE_VIEW_STATE};
    XrView views[2] = {{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};
    uint32_t nViews = 0;
    xrLocateViews(app.session, &vli, &vs, 2, &nViews, views);

    float headYaw = yawOf(views[0].pose.orientation);
    {
        // Inclinación de la cabeza: la componente vertical de su adelante (-Z), para bucear
        const XrQuaternionf& q = views[0].pose.orientation;
        app.headPitch = std::asin(std::clamp(2.0f * (q.w * q.x - q.y * q.z), -1.0f, 1.0f));
    }
    XrVector3f headPos;  // entre los dos ojos
    headPos.x = (views[0].pose.position.x + views[1].pose.position.x) * 0.5f;
    headPos.y = (views[0].pose.position.y + views[1].pose.position.y) * 0.5f;
    headPos.z = (views[0].pose.position.z + views[1].pose.position.z) * 0.5f;
    float animBefore = app.animTime;
    if (vs.viewStateFlags & XR_VIEW_STATE_POSITION_VALID_BIT) {
        const bool centered = app.recenterAt && fs.predictedDisplayTime >= app.recenterAt;
        if (centered) app.cine.centered = true, app.recenterAt = 0, app.eyes.recenter(), app.vertibird.anchored = false, app.seatPlace = app.sittingDown, app.game.recentered(), app.title.recentered(), app.pip.floatingSet = false;
        const float target = app.bodyUp && app.body ? app.body->eyeHeight : 120.0f, was = app.eyes.base();
        app.heightOffset = app.eyes.update(headPos.y, std::min(app.frameDt, 0.1f), app.seated, target);
        if (app.eyes.base() != was)
            LOGI("altura: ojos erguido a %.2f m, %s%s, se suben %.2f m hasta %.0f unidades", app.eyes.base(),
                 app.seated ? "sentado" : "de pie", centered ? ", vista centrada" : "", target / kUnitsPerMeter - app.eyes.base(), target);
    }
    {
        XrPosef head = views[0].pose;
        float m[16];
        poseMatrix(head, m);
        for (int i = 0; i < 3; ++i) app.lookStage[i] = -m[8 + i];
    }
    updatePlayer(app, fs.predictedDisplayTime, headYaw, headPos);
    {
        float eye[3];
        stageToWorld(app, headPos, eye);
        updateExposure(app, app.frameDt, eye, -(app.playerYaw + headYaw));
    }
    {
        PipInfo info;
        if (app.ready && app.loaded) {
            const f3::CellScene& sc = app.loaded->scene;
            info.cell = sc.cellEditorId;
            std::memcpy(info.pos, app.feetWorld, sizeof(info.pos));
            for (const f3::Placement& p : sc.placements) info.npcs += p.actor ? 1 : 0;
            info.doors = int(sc.doors.size());
        } else if (app.exterior.active()) {
            std::memcpy(info.pos, app.feetWorld, sizeof(info.pos));
        }
        applyOptions(app, false);
        if (app.loading.active()) pipboyIgnoreHeld(app.pip);
        else if (!app.title.inGame()) pipboyUpdate(app.pip, app.session, app.space, fs.predictedDisplayTime, double(fs.predictedDisplayTime) * 1e-9, info);
    }
    updatePointer(app, fs.predictedDisplayTime);
    {
        initSystems(app);
        // Partida nueva: en cuanto esté el ESM leído y la celda en la GPU
        applyMove(app);
        bool outside = app.exterior.active();
        bool cellReady = outside ? app.exterior.ready(app.player) : app.ready && app.loaded;
        if (app.title.active()) updateTitle(app, views[0].pose, headPos);
        if (app.newGame && app.esm && cellReady && !app.game.requested())
            app.game.request(app.esm, app.loaded ? app.loaded->scene.cellEditorId : "Vault101d", std::move(app.startSave), app.newOutside);
        XrPosef head = views[0].pose;
        head.position = headPos;
        float body[3];
        stageToWorld(app, headPos, body);
        std::memcpy(app.eyeWorld, body, sizeof(app.eyeWorld));
        if (app.headToPlayer) std::memcpy(body, app.player, sizeof(body));  // lo acaban de mover: ahí irá la cabeza
        // Los pies. Con la cámara animada, el suelo del que salió: player va colgado de los ojos, y tumbado en la mesa de la
        // sonda la partida (y lo que se guardara ahí) tenía al jugador 75 unidades bajo el suelo
        body[2] = app.cine.on && !app.cine.moved ? app.cine.camera.base[2] : app.stepEase.feet(app.player[2]);
        std::memcpy(app.feetWorld, body, sizeof(app.feetWorld));
        app.gameInput.sneaking = app.clicks.crouched;
        app.gameInput.lookYaw = -(app.playerYaw + headYaw);
        if (f3::Image im; app.savePicture.poll(im)) app.game.setPicture(im);
        if (f3::Image im; app.markPicture.poll(im)) app.marks.photo(app.markTaken, im);
        if (f3::GameWorld* w = app.game.world()) {
            const bool led = app.cine.on && !app.cine.moved;
            w->setPlayerCamera(led ? app.cine.camera.base : nullptr, app.cine.camera.yaw);
            if (w->frozen()) app.idles.hold(app.animTime - animBefore);  // en pausa, la escena de la sonda no sigue sin el mundo
        }
        app.game.update(app.animTime - animBefore, cellReady, body, -app.playerYaw, head, app.gameInput);
        if (f3::GameWorld* w = app.game.world(); w && app.exterior.active()) {
            for (auto [x, y] : app.exterior.takeShown()) {
                // Si la celda que llega trae a alguien que ya estaba suelto, se queda la celda con él
                for (auto& b : app.extras.batches())
                    for (f3::Placement& p : b->scene.placements)
                        if (!p.hidden && app.exterior.hasRef(p.refId)) {
                            const uint32_t ref = p.refId;
                            f3::RefPlace at;
                            app.extras.remove(ref);
                            if (app.extras.describe(ref, at)) app.exterior.enableRef(ref, true), app.exterior.moveRef(ref, at.pos, at.rot);
                        }
                w->exteriorCellShown(x, y);
            }
            app.exterior.setDays(w->daysPassed());
            app.exterior.setHour(float(w->hour()));  // el reloj es el de la partida, más el desfase del cielo
        }
    }
    if (app.game.active() && f3::newYearSeason && std::fabs(app.animTime - app.festiveAsk) >= 1) {
        app.festiveAsk = app.animTime;
        for (const f3::RefPlace& p : f3::festivePlaces(coopPlace(app))) app.extras.want(p.ref);
    }
    if (app.game.active() && (app.exterior.active() || (app.ready && app.loaded)))
        app.extras.update(app.esm, app.gameData, app.exterior.active() ? nullptr : &app.loaded->scene, app.animTime - animBefore);
    updateVertibird(app, std::min(app.frameDt, 0.1f));
    updateRadio(app, std::min(app.frameDt, 0.1f));
    if (app.video.active()) {
        XrPosef head = views[0].pose;
        head.position = headPos;
        app.video.update(head, app.videoSkip);
    }
    {
        // Brújula: mirando con la cabeza, y sin nada delante (menús, V.A.T.S., título, vídeos, editor de cara)
        XrPosef head = views[0].pose;
        head.position = headPos;
        float m[16], me[3], front[3];
        poseMatrix(head, m);
        stageToWorld(app, headPos, me);
        stageToWorld(app, {headPos.x - m[8], headPos.y - m[9], headPos.z - m[10]}, front);
        float look[3], far = 0;
        for (int i = 0; i < 3; ++i) look[i] = front[i] - me[i], far += look[i] * look[i];
        for (float& v : look) v /= std::max(std::sqrt(far), 1e-3f);
        // Mirando casi a plomo el rumbo sale de lo alto de la cabeza
        if (std::hypot(m[8], m[10]) < 0.2f) {
            const float s = m[9] > 0 ? 1.0f : -1.0f;  // mirando abajo, lo alto de la cabeza cae hacia delante
            stageToWorld(app, {headPos.x + s * m[4], headPos.y, headPos.z + s * m[6]}, front);
        }
        const bool clear = app.systemsUp && !menuInFront(app) && !app.pip.open && !app.cine.on;
        app.compass.update(app.animTime - animBefore, app.game.world(), app.character.get(), app.systemsUp ? app.combat.combat() : nullptr,
                           app.gameData.get(), clear, m, me, std::atan2(front[0] - me[0], front[1] - me[1]), look);
    }
    updateCine(app, headYaw, headPos);
    {
        // El menú de un bebé (libro S.P.E.C.I.A.L.) va delante de la cabeza: no tiene antebrazo donde ponerlo
        XrPosef head = views[0].pose;
        head.position = headPos;
        float m[16];
        poseMatrix(head, m);
        if (vs.viewStateFlags & XR_VIEW_STATE_POSITION_VALID_BIT) pipboySetHead(app.pip, m);
    }
    updateBody(app, fs.predictedDisplayTime, headYaw, headPos, views[0].pose.orientation, app.animTime - animBefore);
    updateCoop(app, headPos, app.animTime - animBefore);
    updateHelp(app, app.animTime - animBefore);
    {
        XrPosef head = views[0].pose;
        head.position = headPos;
        updateSystems(app, app.animTime - animBefore, head);
        applyMove(app);
        updateLoading(app, head);
    }
    setBulletView(app, true, headYaw, headPos);
    {
        XrPosef head = views[0].pose;
        head.position = headPos;
        updateAudio(app, head, app.animTime - animBefore);
    }

    XrCompositionLayerProjectionView pv[2] = {{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW},
                                              {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}};
    bool render = fs.shouldRender && nViews == 2 &&
                  (vs.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT) != 0;
    App::SessionPerf& parts = app.sessionPerf;
    parts.simMs += msSince(cpuStart) - begun, parts.waitMs += begun, parts.maxWaitMs = std::max(parts.maxWaitMs, begun);
    const auto poseStart = std::chrono::steady_clock::now();
    if (render) {
        const Mat4 w2s = worldToStage(app);
        const auto frustum = [&](int e) { return Frustum((projection(views[e].fov, 0.05f, f3x::ExteriorView::kFarMeters) * viewFromPose(views[e].pose) * w2s).m); };
        updatePalettes(app, {frustum(0), frustum(1)});
    }
    if (render) {
        XrPosef head = views[0].pose;
        head.position = headPos;
        updateFx(app, head, app.animTime - animBefore);
        // Con todos posados: los carteles, delante de los personajes y paredes que tengan detrás
        const float at[3] = {headPos.x, headPos.y, headPos.z};
        app.textDepth.view(at, worldToStage(app).m);
        std::vector<f3::TextPanel> more;
        if (app.compass.shown()) more.push_back(app.compass.panel());
        if (app.compass.foeShown()) more.push_back(app.compass.foePanel());
        if (app.systemsUp && app.combat.vatsScreenShown()) more.push_back(app.combat.vatsPanel());
        if (app.title.inGame()) more = {app.title.panel()};
        app.game.placeText(app.textDepth, app.frameDt, app.headPitch, std::move(more));
        app.compass.setDistance(app.textDepth.distance());
        app.title.setDistance(app.textDepth.distance());
        app.combat.setVatsDistance(app.textDepth.distance());
        const Mat4 toStage = worldToStage(app);
        const auto stage = [&](const float w[3], float o[3]) { for (int i = 0; i < 3; ++i) o[i] = toStage.m[i] * w[0] + toStage.m[4 + i] * w[1] + toStage.m[8 + i] * w[2] + toStage.m[12 + i]; };
        float elbow[2][3], wrist[2][3];
        for (int h = 0; h < 2; ++h) stage(app.elbowAt[h], elbow[h]), stage(app.wristAt[h], wrist[h]);
        app.compass.setHand(app.rawHand[0].valid && !app.bodyPalette.empty() && !app.bulletOn ? elbow[0] : nullptr, wrist[0], at, app.frameDt);
        updateHandHints(app, elbow, wrist, at);
    }
    updateMenuRay(app, headPos, fs.predictedDisplayTime);
    parts.poseMs += msSince(poseStart);
    const auto drawStart = std::chrono::steady_clock::now();
    const double coverBefore = parts.coverMs;
    const long drawnBefore = parts.drawn;
    double waited = 0;
    f3x::SpaceWarp& warp = f3x::SpaceWarp::get();
    if (render) {
        Mat4 w2s = worldToStage(app);
        // Con un menú delante, a todos los fotogramas: las letras se leen mejor. Y siguiendo la bala no se puede adivinar nada
        f3x::Stereo& stereo = f3x::Stereo::get();
        const bool preset = app.activeRenderMode != f3::GameOptions::Custom;
        warp.frame((preset || app.options.spaceWarp) && app.spaceWarp && (app.ready || app.exterior.active()) && !menuInFront(app) && !app.pip.open &&
                   !app.bulletOn, w2s.m);
        if (app.vertibird.craft.aboard && app.vertibird.ready() && app.vertibird.cabin()) {
            float lo[3], hi[3];
            const float* at = app.vertibird.room(lo, hi);
            warp.ride(at, lo, hi);
        }
        setFoveation(app, !warp.on());
        // Los planos, los del mundo que se pinta (todo comparte el búfer de profundidad)
        const bool ext = app.exterior.active();
        const float nearZ = ext ? 0.1f : 0.05f, farZ = ext ? app.exterior.farMeters() : 400.0f;
        Mat4 proj[2], view[2];
        float eyes[2][3], p[2][16], v[2][16];
        for (int e = 0; e < 2; ++e) {
            proj[e] = projection(views[e].fov, nearZ, farZ), view[e] = viewFromPose(views[e].pose);
            std::memcpy(p[e], proj[e].m, sizeof p[e]), std::memcpy(v[e], view[e].m, sizeof v[e]);
            stageToWorld(app, views[e].pose.position, eyes[e]);
        }
        const bool titleOnly = app.title.active() && !app.title.inGame();
        const bool world = !app.video.active() && !titleOnly && !app.loading.active();
        float lens[3], lensRight[3], lensUp[3];
        if (ext && world) app.exterior.castSun(app.player, app.renderScale.load()), app.exterior.castMirror();
        const bool scoped = world && app.systemsUp && renderScope(app, eyes, ext && app.exterior.ready(app.player), lens, lensRight, lensUp);
        if (app.farTest.on()) {
            app.farTest.advance(warp.on() && world ? double(app.frameDt) : 0.0);
            if (!app.farTest.on()) {
                static const char* const kNames[] = {"con ellas", "sin ellas"};
                for (int i = 0; i < f3::FarTest::kLooks; ++i) {
                    const auto l = f3::FarTest::Look(i);
                    LOGI("prueba de las sombras lejanas, %s: %.2f ms a %.0f MHz; serían %.2f a %.0f (%d medidas)", kNames[i], app.farTest.raw(l), app.farTest.clock(l),
                         app.farTest.mean(l), f3::FarTest::kMhz, app.farTest.samples(l));
                }
                LOGI("prueba de las sombras lejanas: %s, cuestan %.2f ms; resolución al %.0f %%", app.farTest.done() ? "acabada" : "sin medidas", app.farTest.saves(),
                     100 * double(app.renderScale.value()));
            }
        }
        app.exterior.holdStill(app.farTest.on());
        app.exterior.farShadows(!warp.on() || app.farTest.look() == f3::FarTest::kWith);  // con un menú delante, como siempre
        stereo.frame(p, v, eyes);
        const bool both = stereo.on();  // el mundo se pinta una vez, con las matrices del ojo izquierdo

        app.samples = f3::eyeSamples(warp.on(), preset ? 2 : app.options.samples(), stereo.maxSamples(),
                                     stereo.explicitResolve() || stereo.multiviewDepth());
        const float scale = chooseScale(app, fs, warp.on(), world);
        // Con SpaceWarp, una imagen de ese tamaño y entera; sin él, un trozo de la grande
        Swapchain* whole = nullptr;
        if (warp.on())
            for (Swapchain& s : app.smaller)
                if (std::fabs(s.scale - scale) < 0.01f) whole = &s;
        Swapchain& sc = whole ? *whole : app.swapchain;
        const f3::RenderScale::Rect rect = f3::RenderScale::rect(sc.width, sc.height, whole ? 1.0f : scale);
        uint32_t idx = 0;
        const auto waitStart = std::chrono::steady_clock::now();
        XrSwapchainImageAcquireInfo ai{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
        xrAcquireSwapchainImage(sc.handle, &ai, &idx);
        XrSwapchainImageWaitInfo swi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
        swi.timeout = XR_INFINITE_DURATION;
        xrWaitSwapchainImage(sc.handle, &swi);
        waited += msSince(waitStart);

        if (world)
            for (int e = 0; e < 2; ++e) warp.place(e, p[e], v[e], nearZ, farZ);
        for (int e = 0; e < stereo.passes(); ++e) {
            stereo.bind(sc.images[idx].image, e, app.samples);
            glViewport(rect.x, rect.y, rect.w, rect.h);
            const bool outside = ext && app.exterior.ready(app.player);
            if (!world) glClearColor(0, 0, 0, 1);
            else if (outside) glClearColor(app.exterior.skyColor()[0], app.exterior.skyColor()[1], app.exterior.skyColor()[2], 1);
            else if (app.ready) glClearColor(0.02f, 0.02f, 0.02f, 1);
            else if (app.loadDone && app.loaded && !app.loaded->error.empty()) glClearColor(0.35f, 0.05f, 0.05f, 1);  // error: rojo
            else glClearColor(0.05f, 0.12f, 0.06f, 1);  // cargando: verde Pip-Boy oscuro
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            stereo.cleared();
            const Mat4 eyeVp = proj[e] * view[e], vp = eyeVp * w2s;
            const float* eye = eyes[e];
            if (app.video.active()) {
                app.video.draw(eyeVp.m);  // solo el vídeo, en una sala a oscuras
            } else if (titleOnly) {
                app.title.draw(eyeVp.m);
                app.menuRay.draw(eyeVp.m);
            } else if (app.loading.active()) {
                app.loading.draw(eyeVp.m);
            } else {
                warp.begin(e, both);
                app.exterior.highlight(app.markPhotos.empty());
                const bool riding = ext && app.exterior.worldId() == app.vertibird.world && app.vertibird.craft.aboard && app.vertibird.inside();
                if (riding) drawVertibird(app, vp, eye, true, false);
                app.exterior.windows(riding ? &app.vertibird.scene() : nullptr, riding ? &app.vertibird.walls() : nullptr);
                if (ext) app.exterior.draw(vp.m, eye, true);
                app.exterior.windows(nullptr, nullptr);
                if (app.ready) {
                    const auto coverStart = std::chrono::steady_clock::now();
                    auto cover = [&](const float m[16], const float at[3]) {
                        app.loaded->occlusion.begin(app.loaded->scene, m, at,
                                                    [&app](int i) { return !app.doorAnim.shapeDeltas(i) && !app.fx.shapes(i); });
                    };
                    cover(vp.m, eye);
                    if (both) {
                        // Lo que ve el izquierdo se queda apuntado como visto; con las paredes del derecho puestas, tapado
                        // es lo que no ve ninguno de los dos
                        const f3x::EyesFrustum fr = stereo.frustum(vp.m);
                        noteSeen(app, app.loaded->scene, app.doorAnim, app.fx, fr);
                        for (auto& b : app.extras.batches()) noteSeen(app, b->scene, b->anim, b->fx, fr);
                        cover((proj[1] * view[1] * w2s).m, eyes[1]);
                    }
                    app.sessionPerf.coverMs += msSince(coverStart);
                    drawScene(app, app.loaded->scene, app.loaded->scene, app.models, app.textures, app.palettes, app.doorAnim, app.fx, vp, eye);
                }
                // Lo que ha puesto la partida (PlaceAtMe, los que llegan de otra celda)
                if (!app.extras.batches().empty() && (app.ready || ext)) {
                    const f3::CellScene& light = ext ? app.exterior.lighting() : app.loaded->scene;
                    for (auto& b : app.extras.batches())
                        drawScene(app, b->scene, light, b->models, b->textures, b->palettes, b->anim, b->fx, vp, eye);
                }
                if (app.loaded) app.loaded->occlusion.end();
                drawVertibird(app, vp, eye, !riding, true);
                if (!app.bulletOn) drawBody(app, vp, eye);
                drawFriends(app, vp, eye);
                drawHeld(app, vp, eye);
                drawParticles(app, vp, eye);
                if (app.systemsUp) app.combat.draw(vp.m, eye);
                drawLaser(app, vp, eye);
                for (int i = 0; i < App::kFriends; ++i) drawBadge(app, vp, eye, i);
                if (scoped) app.scope.drawLens(vp.m, lens, lensRight, lensUp, f3::scopeLens(app.scopeAt.radius));

                app.compass.draw(eyeVp.m);  // antes del fundido: también la tapa
                drawTunnel(app, views[e].fov);
                drawFade(app);
                drawBrightness(app);
                if (app.title.inGame()) {
                    app.title.draw(eyeVp.m);
                } else {
                    pipboyDraw(app.pip, eyeVp.m);
                    app.game.draw(eyeVp.m);
                }
                app.handHints.draw(eyeVp.m);
                if (app.raceMenu.isOpen()) app.raceMenu.draw(eyeVp.m);
                app.menuRay.draw(eyeVp.m);
                if (app.coop.active()) {
                    XrPosef head = views[0].pose;
                    head.position = headPos;
                    Mat4 m;
                    app.game.textPose(head);
                    poseMatrix(head, m.m);
                    app.coop.drawText((eyeVp * m).m);
                }
            }
            const bool copying = stereo.multiviewDepth();
            stereo.finish(warp.recording());
            // Si la copia ha fallado, no enviar una profundidad inválida al compositor.
            if (!copying || stereo.multiviewDepth()) warp.end(stereo.depth(), rect.x, rect.y, rect.w, rect.h);
        }

        if (world && app.game.wantsPicture())
            app.savePicture.take(sc.images[idx].image, 0, rect.x, rect.y, rect.w, rect.h, p[0], sc.format);
        if (world && !app.markPhotos.empty() && !app.markPicture.busy()) {
            app.markTaken = app.markPhotos.front();
            app.markPhotos.erase(app.markPhotos.begin());
            app.markPicture.take(sc.images[idx].image, 0, rect.x, rect.y, rect.w, rect.h, p[0], sc.format);
        }

        XrSwapchainImageReleaseInfo ri{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
        xrReleaseSwapchainImage(sc.handle, &ri);
        for (int e = 0; e < 2; ++e) {
            pv[e].pose = views[e].pose;
            pv[e].fov = views[e].fov;
            pv[e].subImage.swapchain = sc.handle;
            pv[e].subImage.imageArrayIndex = uint32_t(e);
            pv[e].subImage.imageRect = {{rect.x, rect.y}, {rect.w, rect.h}};
        }
    }

    {
        const double draw = msSince(drawStart) - waited - (parts.coverMs - coverBefore);
        parts.drawMs += draw, parts.waitMs += waited;
        parts.maxDrawMs = std::max(parts.maxDrawMs, draw), parts.maxWaitMs = std::max(parts.maxWaitMs, waited);
        parts.maxDrawn = std::max(parts.maxDrawn, parts.drawn - drawnBefore);
    }
    setBulletView(app, false, headYaw, headPos);
    if (render) warp.attach(pv);
    XrCompositionLayerProjection layer{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    layer.space = app.space;
    layer.viewCount = 2;
    layer.views = pv;
    const XrCompositionLayerBaseHeader* layers[] = {reinterpret_cast<XrCompositionLayerBaseHeader*>(&layer)};
    XrFrameEndInfo ei{XR_TYPE_FRAME_END_INFO};
    ei.displayTime = fs.predictedDisplayTime;
    ei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    ei.layerCount = render ? 1 : 0;
    ei.layers = layers;
    const double cpuMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - cpuStart).count();
    noteSession(app, fs.predictedDisplayTime, fs.predictedDisplayPeriod, cpuMs);
    notePerf(app, fs.predictedDisplayTime, cpuMs);
    xrEndFrame(app.session, &ei);
}

void onCmd(android_app* a, int32_t cmd) {
    auto* app = static_cast<App*>(a->userData);
    if (cmd == APP_CMD_RESUME) {
        app->resumed = true;
        LOGI("aplicación: en marcha");
        f3a::pause(false);
    } else if (cmd == APP_CMD_PAUSE) {
        app->resumed = false;
        app->game.flushSave();
        f3a::pause(true);
        LOGI("aplicación: en pausa");
        f3::SessionLog::get().flush();
    }
}

}  // namespace

void android_main(android_app* a) {
    if (const char* ext = a->activity->externalDataPath)
        f3::SessionLog::get().start(ext, "F3Quest " F3_VERSION ", commit " F3_COMMIT);
    auto owned = std::make_unique<App>();
    App& app = *owned;
    app.android = a;
    a->userData = &app;
    a->onAppCmd = onCmd;
    a->activity->vm->AttachCurrentThread(&app.env, nullptr);

    if (!initXr(app)) {
        LOGE("no se pudo iniciar OpenXR");
        ANativeActivity_finish(a->activity);
    } else {
        // Tamaño del Pip-Boy: un número (1.3) en "tamano_pipboy", en Android/data/io.f3quest/files (world/player_body.h)
        if (const char* ext = a->activity->externalDataPath) {
            char text[32] = "";
            if (FILE* f = std::fopen((std::string(ext) + "/tamano_pipboy").c_str(), "rb")) {
                text[std::fread(text, 1, sizeof(text) - 1, f)] = 0;
                std::fclose(f);
            }
            f3::PipboySize::value = f3::PipboySize::parse(text);
            LOGI("tamaño del Pip-Boy: %.2f", f3::PipboySize::value);
        }
        pipboyLoad(app.pip, std::string(a->activity->internalDataPath ? a->activity->internalDataPath : "") +
                                "/pipboy_panel2.txt");  // pipboy_panel.txt era del panel plano: con la malla no casa
        connectGame(app);
        startLoading(app);
    }

    while (!a->destroyRequested) {
        int events;
        android_poll_source* src;
        int timeout = (app.running || app.resumed) ? 0 : 100;
        while (ALooper_pollOnce(timeout, nullptr, &events, (void**)&src) >= 0) {
            if (src) src->process(a, src);
            if (a->destroyRequested) break;
            timeout = 0;
        }
        if (app.instance == XR_NULL_HANDLE) continue;
        pollEvents(app);
        if (app.running) renderFrame(app);
    }

    a->onAppCmd = nullptr;
    app.coop.close();
    app.help.close();
    app.help.online(nullptr, "");  // suelta lo que tiene de Java, con el hilo aún unido a él
    if (app.snowTexture) glDeleteTextures(1, &app.snowTexture);
    f3a::shutdown();
    HandInput::get().quit();
    if (app.session) xrDestroySession(app.session);
    if (app.instance) xrDestroyInstance(app.instance);
    faceAnimReset();
    const EGLDisplay display = app.display;
    const EGLContext context = app.context;
    const EGLSurface surface = app.surface;
    // Al salir con la carga a medias (Update, en cuanto se ve el menú) la App se queda hasta que acaba. Aquí no se espera:
    // la pantalla siguiente ya está abierta, y su hilo sí nos espera a nosotros
    if (!app.loaders) owned.reset();
    else std::thread([p = owned.release()] {
        while (p->loaders) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        delete p;
    }).detach();
    // Con el contexto se va lo que quede en la gráfica: el proceso puede seguir (Data, Update, volver al menú)
    if (context != EGL_NO_CONTEXT) {
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (surface != EGL_NO_SURFACE) eglDestroySurface(display, surface);
        eglDestroyContext(display, context);
    }
    a->activity->vm->DetachCurrentThread();
    LOGI("aplicación: cerrada");
    f3::SessionLog::get().stop();
}
