#include "log.h"
#include "exterior_gl.h"

#include "face_anim_vr.h"
#include "bones_gl.h"
#include "burst_gl.h"
#include "frustum.h"
#include "space_warp.h"
#include "stereo.h"
#include "texture_gl.h"
#include "world/origami.h"
#include "world/vertibird.h"
#include "world/light_flicker.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "data/dds.h"
#include "audio_android.h"
#include "world/actor.h"

#ifdef __ANDROID__
#define XLOGI(...) F3LOG(ANDROID_LOG_INFO, __VA_ARGS__)
#define XLOGE(...) F3LOG(ANDROID_LOG_ERROR, __VA_ARGS__)
#else
#define XLOGI(...) (std::fprintf(stderr, __VA_ARGS__), std::fputc('\n', stderr))
#define XLOGE(...) (std::fprintf(stderr, __VA_ARGS__), std::fputc('\n', stderr))
#endif

namespace f3x {
namespace {

// Tamaño máximo al decodificar: el suelo se ve de cerca; los objetos, a menos resolución para ahorrar memoria
constexpr int kTerrainTexSize = 1024;
// Lo que se sube a la GPU por fotograma, para no dar tirones
// Reloj monotónico en ms (para medir y para el presupuesto de subidas)
double nowMs() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
// Objetos pequeños (radio menor que esto) que se dejan de pintar a partir de kSmallObjectDistance
constexpr float kSmallObjectRadius = 64.0f;
constexpr float kSmallObjectDistance = 6000.0f;

// ---------------------------------------------------------------- shaders
const char* kTerrainVs = R"(#version 300 es
layout(location=0) in vec3 aPos;     // mundo del juego
layout(location=1) in vec3 aNrm;
layout(location=2) in vec4 aCol;
layout(location=3) in vec4 aW0;      // opacidad de las capas 0-3
layout(location=4) in vec2 aW1;      // capas 4-5
uniform mat4 uVp;
uniform vec3 uEye;
uniform vec3 uAmbient;               // ambiente y sol en gamma: se suman así y se pasan a lineal (como el juego)
uniform vec3 uSun;
uniform vec3 uSunDir;
uniform vec2 uOrigin;                // esquina de la celda (múltiplo de la repetición de la textura)
uniform int uLightCount;             // luces puntuales (lineales, se suman a la luz ya pasada a lineal)
uniform vec3 uLightPos[8];
uniform vec3 uLightColor[8];
uniform float uLightRadius[8];
//LAMPVS
//SUNVS
out highp vec2 vUv;
out vec3 vLit;
#if defined(RELIEF) || defined(SUNFAR)
out vec3 vPoint;       // lo que dan las luces cercanas
#endif
out vec3 vCol;
out vec4 vW0;
out vec2 vW1;
out highp float vDist;
void main() {
    vUv = (aPos.xy - uOrigin) / TILE;
    vec3 n = normalize(aNrm);
    // De noche el papel se ve pálido: es cosa de la bebida, y la cifra se tiene que leer igual
    vec3 lit = pow(min(uAmbient + uSun * max(dot(n, uSunDir), 0.0), vec3(1.0)), vec3(2.2));
#if defined(RELIEF) || defined(SUNFAR)
    vPoint = lit;
#endif
    for (int i = 0; i < 8; ++i) {
        if (i >= uLightCount) break;
        vec3 d = uLightPos[i] - aPos;
        float d2 = dot(d, d);
        float att = 1.0 - d2 / (uLightRadius[i] * uLightRadius[i]);
        if (att <= 0.0) continue;
        float nl = dot(n, d) / (sqrt(d2) + 1e-4);
        if (nl > 0.0) lit += uLightColor[i] * att * nl;
    }
    vLit = lit;
    vCol = aCol.rgb;
    lampAt(aPos, n);
#if defined(RELIEF) || defined(SUNFAR)
    vPoint = lit - vPoint;
    sunAt(aPos, n);
#endif
    vW0 = aW0;
    vW1 = aW1;
    vDist = length(aPos - EYE_OF(uEye));
    gl_Position = TO_EYE(uVp * vec4(aPos, 1.0));
})";

const char* kTerrainFs = R"(#version 300 es
precision mediump float;
in highp vec2 vUv;
in vec3 vLit;
#if defined(RELIEF) || defined(SUNFAR)
in vec3 vPoint;
#endif
in vec3 vCol;
in vec4 vW0;
in vec2 vW1;
in highp float vDist;
uniform sampler2D uBase;
uniform sampler2D uL0, uL1, uL2, uL3, uL4, uL5;
uniform int uLayers;
uniform vec3 uFogColor;
uniform highp vec3 uFog;    // cerca, lejos, potencia
//GRADE
//LAMPFS
//SUNFS
out vec4 oColor;
float fogAmount(highp float d) {  // en highp: la niebla de fuera llega a 250000, más de lo que cabe en mediump (65504)
    return uFog.y > uFog.x ? 1.0 - pow(clamp((uFog.y - d) / (uFog.y - uFog.x), 0.0, 1.0), uFog.z) : 0.0;
}
void main() {
    vec3 c = texture(uBase, vUv).rgb;
    // Las capas se pintan encima en orden, cada una con su opacidad por vértice
    if (uLayers > 0) c = mix(c, texture(uL0, vUv).rgb, vW0.x);
    if (uLayers > 1) c = mix(c, texture(uL1, vUv).rgb, vW0.y);
    if (uLayers > 2) c = mix(c, texture(uL2, vUv).rgb, vW0.z);
    if (uLayers > 3) c = mix(c, texture(uL3, vUv).rgb, vW0.w);
    if (uLayers > 4) c = mix(c, texture(uL4, vUv).rgb, vW1.x);
    if (uLayers > 5) c = mix(c, texture(uL5, vUv).rgb, vW1.y);
#ifdef RELIEF
    vec3 more = uSpotCount > 0 ? lampSpots(normalize(vNrm)) : vec3(0.0);
#else
    vec3 more = vec3(0.0);
#endif
#if defined(RELIEF) || defined(SUNFAR)
    vec3 lit = sunlit(vLit, vPoint);
#else
    vec3 lit = vLit;
#endif
    c *= withLamp(lit, -1.0, more) * vCol;
    oColor = vec4(grade(mix(c, uFogColor, fogAmount(vDist)), 1.0), 1.0);
})";

// Objetos: como el shader de los interiores (piel en la GPU para los personajes, luces puntuales), con la luz
// del cielo sumada en gamma
const char* kObjectVs = R"(#version 300 es
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNrm;
layout(location=2) in vec2 aUv;
layout(location=3) in vec4 aCol;
layout(location=4) in vec4 aBone;    // índices de hueso (bytes sin normalizar)
layout(location=5) in vec4 aWeight;  // pesos (bytes normalizados)
uniform int uSkinned;                // 1: personaje animado, la posición está en espacio de la malla
//BONES  uBones: 3 filas (rotación·escala | traslación) por hueso, hasta 64 huesos (bones_gl.h)
uniform int uLightCount;
uniform vec3 uLightPos[8];
uniform vec3 uLightColor[8];
uniform float uLightRadius[8];
uniform mat4 uVp;
uniform mat4 uModel;
uniform vec3 uEye;
uniform vec3 uAmbient;
uniform vec3 uSun;
uniform vec3 uSunDir;
//FXVS
//RELIEFVS
//LAMPVS
//SUNVS
#if defined(RELIEF) || defined(SUNFAR)
out vec3 vPoint;       // lo que dan las luces cercanas (lineal) y por dónde les da
#endif
#ifdef RELIEF
out vec3 vPointDir;
#endif
out vec4 vCol;
out vec3 vLit;
out highp float vDist;
out highp vec2 vWorld;
void main() {
    vec3 pos = aPos;
    vec3 nrm = aNrm;
#ifdef RELIEF
    vec3 tangent = aTan.xyz;
#endif
    if (uSkinned == 1) {
        // Los 4 pesos más fuertes no suman 1: se normalizan (como en los interiores)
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
    vec4 w = uModel * vec4(pos, 1.0);
    vWorld = w.xy;
    vec3 n = normalize(mat3(uModel) * nrm);
    vec3 lit = pow(min(uAmbient + uSun * max(dot(n, uSunDir), 0.0), vec3(1.0)), vec3(2.2));
#if defined(RELIEF) || defined(SUNFAR)
    vec3 sunOnly = lit;
#endif
#ifdef RELIEF
    vec3 from = vec3(0.0);
#endif
    for (int i = 0; i < 8; ++i) {
        if (i >= uLightCount) break;
        vec3 d = uLightPos[i] - w.xyz;
        float d2 = dot(d, d);
        float att = 1.0 - d2 / (uLightRadius[i] * uLightRadius[i]);
        if (att <= 0.0) continue;
        float nl = dot(n, d) / (sqrt(d2) + 1e-4);
        if (nl > 0.0) lit += uLightColor[i] * att * nl;
#ifdef RELIEF
        if (nl > 0.0) from += d / (sqrt(d2) + 1e-4) * (att * nl * dot(uLightColor[i], vec3(1.0)));
#endif
    }
    vLit = lit;
    lampAt(w.xyz, n);
#if defined(RELIEF) || defined(SUNFAR)
    sunAt(w.xyz, n);
    vPoint = lit - sunOnly;
#endif
#ifdef RELIEF
    vPointDir = from;
    vTan = vec4(mat3(uModel) * tangent, aTan.w);
    vToEye = EYE_OF(uEye) - w.xyz;
#endif
    vUv = fxUv(aUv);
    vCol = aCol;
    vFall = fxFall(mat3(uModel) * nrm, EYE_OF(uEye) - w.xyz);
    vDist = length(w.xyz - EYE_OF(uEye));
    gl_Position = TO_EYE(uVp * w);
})";

const char* kObjectFs = R"(#version 300 es
precision mediump float;
//FXFS
in vec4 vCol;
in vec3 vLit;
in highp float vDist;
uniform sampler2D uTex;
uniform int uHasTex;
uniform int uUnlit;
uniform int uAdditive;
uniform float uAlphaRef;
uniform float uAlphaTop;   // > 0: solo lo que quede por debajo (los bordes del pelo)
uniform float uMatAlpha;
uniform vec3 uEmissive;
uniform sampler2D uGlow;   // mapa de brillo: qué parte de la forma emite su luz propia
uniform int uHasGlow;
//RELIEFFS
//LAMPFS
//SUNFS
#if defined(RELIEF) || defined(SUNFAR)
in vec3 vPoint;
#endif
#ifdef RELIEF
in vec3 vPointDir;
uniform highp vec3 uAmbient;  // highp: como en el otro shader, o no se dejan juntar
uniform highp vec3 uSun;
uniform highp vec3 uSunDir;
// La luz con relieve: el sol, por píxel; las luces cercanas, las del vértice, según se incline el relieve hacia ellas
vec3 reliefLit() {
    vec3 n = normalize(vNrm);
    reliefAt(n, vDist);
    float facing = max(dot(rBump, uSunDir), 0.0), seen = max(facing, dot(n, uSunDir)) > 0.0 ? sunSeen() : 1.0;
    vec3 lit = pow(min(uAmbient + uSun * (facing * seen), vec3(1.0)), vec3(2.2));
    shineFrom(uSunDir, uSun, seen);
    float near = length(vPointDir);
    if (near > 1e-3) {
        vec3 l = vPointDir / near;
        lit += vPoint * clamp(max(dot(rBump, l), 0.0) / max(dot(n, l), 0.25), 0.0, 2.0);
        shineFrom(l, sqrt(max(vPoint, 0.0)), 1.0);
    }
    // Donde se apaga el relieve queda la luz por vértice, la misma que llevan los que ya no lo tienen
    vec3 shade = uSunShade + vPoint;
    lit = mix(shade + (vLit - shade) * seen, lit, clamp(float((RELIEF_FAR - vDist) / RELIEF_FADE), 0.0, 1.0));
    vec3 more = uSpotCount > 0 ? lampSpots(rBump) : vec3(0.0);
    if (uLamp == 0) return withLamp(lit, -1.0, more);
    highp float far = length(vLamp.xyz) + 1e-4;
    vec3 l = vec3(vLamp.xyz / far);
    shineFrom(l, uLampColor, spotLevel(vLamp.xyz / far, far, uLampDir, uLampShape, 1e6));
    return withLamp(lit, max(dot(rBump, l), 0.0), more);
}
#endif
uniform vec4 uTint;
uniform vec3 uFogColor;
uniform highp vec3 uFog;    // cerca, lejos, potencia
//GRADE
uniform highp vec4 uHole;  // LOD: no se pinta dentro de este rectángulo (xmin, ymin, xmax, ymax), que ya está con detalle
// LOD de edificios: no se pinta en las celdas que ya tienen sus objetos (fila y, bit x de las celdas alrededor del jugador,
// empezando en la esquina suroeste uHoleCell0)
uniform highp int uHoleOn, uHoleBits[HOLE_SIDE];
uniform highp float uShow;  // lo que va apareciendo (FlightView::shows), a puntos sueltos; 1: entero
uniform highp vec2 uHoleCell0;
in highp vec2 vWorld;
out vec4 oColor;
void main() {
//CUT
    if (vWorld.x > uHole.x && vWorld.y > uHole.y && vWorld.x < uHole.z && vWorld.y < uHole.w) discard;
    if (uShow < 1.0 && fract(52.9829189 * fract(dot(floor(gl_FragCoord.xy), vec2(0.06711056, 0.00583715)))) >= uShow) discard;
    if (uHoleOn != 0) {
        highp ivec2 hc = ivec2(floor((vWorld - uHoleCell0) / 4096.0));
        if (hc.x >= 0 && hc.y >= 0 && hc.x < HOLE_SIDE && hc.y < HOLE_SIDE && ((uHoleBits[hc.y] >> hc.x) & 1) != 0)
            discard;
    }
//END
    vec4 c = uHasTex == 1 ? texture(uTex, vUv) : vec4(0.6, 0.6, 0.6, 1.0);  // sin textura: gris, como en los interiores
    if (uSurface >= 1 && uHasTex == 0) c = vec4(1.0);  // las sombras pintadas solo llevan colores de vértice
    c *= (uSurface >= 1 ? vec4(pow(vCol.rgb, vec3(2.2)), vCol.a) : vCol) * uTint;
    c.a *= uMatAlpha * vFall;
//CUT
    if (c.a < uAlphaRef || (uAlphaTop > 0.0 && c.a >= uAlphaTop) || magicHole()) discard;
//END
    if (uUnlit == 1) c.rgb *= uFxColor;
    if (uSurface >= 1) c.a = fxAlpha(c.a, c.rgb, uAdditive == 1 || uSurface == 2);
    vec3 emissive = uHasGlow == 1 ? uEmissive * texture(uGlow, vUv).rgb : uEmissive;
    vec3 rgb = c.rgb;
#ifdef RELIEF
    if (uHasRelief == 1) {
        vec3 lit = reliefLit();
        c.rgb = steelAt(c.rgb) * rDetail;
        rgb = addShine(c.rgb * (lit + emissive), shineSum() + mirrored(lit));
    }
    else
#endif
    if (uUnlit == 0) {
        vec3 more = vec3(0.0), lit = vLit;
#ifdef RELIEF
        if (uSpotCount > 0) more = lampSpots(normalize(vNrm));
#endif
#if defined(RELIEF) || defined(SUNFAR)
        lit = sunlit(vLit, vPoint);
#endif
        rgb = c.rgb * (withLamp(lit, -1.0, more) + emissive);
    }
    rgb = magicOver(rgb);
    highp float f = uFog.y > uFog.x ? 1.0 - pow(clamp((uFog.y - vDist) / (uFog.y - uFog.x), 0.0, 1.0), uFog.z) : 0.0;
    rgb = uAdditive == 1 ? rgb * (1.0 - f) : mix(rgb, uAdditive == 2 ? vec3(1.0) : uFogColor, f);
    if (uAdditive != 2) rgb = grade(rgb, uAdditive == 1 ? 0.0 : 1.0);
    oColor = vec4(rgb, c.a);
})";

// Agua: la fórmula de shadeWater (src/world/water.h). Todo en highp: las coordenadas del mundo, la niebla y la
// potencia del brillo del sol (hasta 1000) no caben en mediump, y en el PC no se nota.
const char* kWaterVs = R"(#version 300 es
layout(location=0) in vec4 aPos;     // mundo del juego y profundidad del agua
uniform mat4 uVp;
uniform highp vec3 uEye;
uniform highp vec4 uScroll;          // desplazamiento de las dos capas de olas
uniform highp float uUvScale;
uniform highp vec4 uSwellUv;         // giro y tamaño del oleaje ancho (waterSwellUv)
uniform highp vec2 uSwell;
out highp vec4 vUv;
out highp vec2 vAt;                  // mundo
out highp vec2 vSwell;
out highp vec4 vEye;                 // del agua al ojo, y profundidad
out highp vec3 vFrom;                // de la cámara del reflejo al agua
uniform highp vec3 uMirPos;
out highp vec2 vRise;                // pendiente de la ondulación
uniform highp vec3 uHeave[HEAVES];   // waterHeave
uniform highp vec3 uTall;            // alto de cada onda
void main() {
    vec2 uv = aPos.xy / uUvScale;
    vUv = vec4(uv, vec2(dot(uv, vec2(0.88, 0.475)), dot(uv, vec2(-0.475, 0.88))) * 1.37) + uScroll;  // waterLayerUv
    // waterRise: la superficie sube y baja
    vec3 p = aPos.xyz;
    vec3 tall = uTall * clamp(aPos.w / HEAVE_DEPTH, 0.0, 1.0) * (1.0 - clamp(distance(aPos.xy, EYE_OF(uEye).xy) / HEAVE_FAR, 0.0, 1.0));
    vec3 a = vec3(dot(uHeave[0].xy, p.xy), dot(uHeave[1].xy, p.xy), dot(uHeave[2].xy, p.xy)) - vec3(uHeave[0].z, uHeave[1].z, uHeave[2].z);
    vec3 c = cos(a) * tall;
    p.z += dot(sin(a), tall);
    vFrom = p - uMirPos;
    vRise = uHeave[0].xy * c.x + uHeave[1].xy * c.y + uHeave[2].xy * c.z;
    vSwell = vec2(dot(aPos.xy, uSwellUv.xy), dot(aPos.xy, uSwellUv.zw)) + uSwell;
    vEye = vec4(EYE_OF(uEye) - p, aPos.w);
    vAt = aPos.xy;
    gl_Position = TO_EYE(uVp * vec4(p, 1.0));
})";

const char* kWaterFs = R"(#version 300 es
precision highp float;
in highp vec4 vUv;
in highp vec4 vEye;
in highp vec2 vSwell;
in highp vec2 vAt;
uniform highp vec4 uHole;            // la lejana no se pinta donde está la de las celdas
uniform highp vec2 uSwell;
uniform highp vec4 uAir;             // desplazamiento del oleaje que se ve desde el aire (waterHighScroll)
uniform float uHigh;                 // waterHigh
in highp vec2 vRise;
in highp vec3 vFrom;
uniform sampler2D uMirror;           // lo que se refleja, pintado desde la cámara de water_mirror.h (solo Quality)
uniform highp vec3 uMirAhead, uMirRight, uMirUp;
uniform float uMirOn;
uniform highp sampler2D uBank;       // por rumbo: tangente del borde, distancia a la orilla, si tapa y su niebla
uniform vec3 uBankColor;             // ya con su luz
uniform vec4 uGlint;                 // color de los destellos (con lo que suman) y pendiente media
uniform highp sampler2D uWaves;      // pendiente de las dos capas (RG y BA)
uniform float uRange;
uniform vec3 uShallow, uDeep, uReflection;
uniform vec4 uOptics;                // brillo del sol, reflectividad, fresnel, orilla (principio)
uniform vec3 uMurk;                  // niebla del agua cerca y lejos, orilla (final)
uniform vec3 uSky[SKY_N];            // cielo a las alturas de kWaterSkyZ
uniform vec3 uAmbient, uSun, uSunDir, uSunPos, uSunColor;
uniform vec3 uFogColor;
uniform vec3 uFog;
//GRADE
out vec4 oColor;                     // color por su opacidad, y 1 - lo que se ve de detrás
float sat(float v) { return clamp(v, 0.0, 1.0); }
vec3 skyAt(float z) {
    vec3 c = mix(uSky[0], uSky[1], sat(z / 0.1));
    c = mix(c, uSky[2], sat((z - 0.1) / 0.15));
    c = mix(c, uSky[3], sat((z - 0.25) / 0.25));
    return mix(c, uSky[4], sat((z - 0.5) / 0.5));
}
void main() {
    if (vEye.w <= 0.0) discard;
    if (vAt.x > uHole.x && vAt.y > uHole.y && vAt.x < uHole.z && vAt.y < uHole.w) discard;
    vec4 w = (texture(uWaves, vUv.xy) * vec4(1.0, 1.0, 0.0, 0.0) + texture(uWaves, vUv.zw) * vec4(0.0, 0.0, 1.0, 1.0)) * 255.0;
    w = (w - 128.0) / 127.0 * uRange;
    vec2 wide = (texture(uWaves, vSwell).xy * 255.0 - 128.0) / 127.0 * uRange;
    float dist = length(vEye.xyz) + 1e-4;
    float flat_ = 1.0 - sat(dist / FLAT);
    vec2 slope = (w.xy + w.zw) * flat_ + wide * SWELL_TALL * (1.0 - sat(dist / (4.0 * FLAT * (1.0 + 3.0 * uHigh)))) + vRise * HEAVE_SHADE;
    if (uHigh > 0.0) {
        highp vec2 big = vSwell - uSwell;
        vec2 air = texture(uWaves, big * HIGH_A + uAir.xy).zw + texture(uWaves, big.yx * HIGH_B + uAir.zw).xy;
        slope += (air * 255.0 - 256.0) / 127.0 * uRange * uHigh * HIGH_TALL;
    }
    vec3 v = vEye.xyz / dist;
    v.z = abs(v.z);
    float path = vEye.w / max(v.z, 0.25);
    float murk = sat((path - uMurk.x) / max(uMurk.y - uMurk.x, 1e-3));
    float edge = sat((path / max(uMurk.y, 1e-3) - uOptics.w) / max(uMurk.z - uOptics.w, 1e-3));
    // La normal de la ola se suma a la vertical: inclina 45 grados como mucho, y en la orilla queda plana
    float sl = edge / sqrt(dot(slope, slope) + 1.0);
    vec3 n = normalize(vec3(-slope * sl, sl + 1.0));
    float nv = dot(n, v);
    float g = 1.0 - sat(nv), g2 = g * g;
    float f = (uOptics.z + (1.0 - uOptics.z) * g2 * g2 * g) * edge;
    vec3 r = 2.0 * nv * n - v;
    vec3 light = pow(min(uAmbient + uSun * max(dot(n, uSunDir), 0.0), vec3(1.0)), vec3(2.2));
    vec3 body = pow(mix(uShallow, uDeep, murk), vec3(2.2)) * light;
    // Orilla o edificio, si el reflejo queda por debajo de su borde y lo que se mira está antes que él
    vec3 up = skyAt(sat(r.z));
    float rt = max(r.z, 0.0) / (length(r.xy) + 1e-4);
    vec4 b = textureLod(uBank, vec2(atan(r.y, r.x) * 0.15915494, 0.5), 0.0);
    // De lejos una ola ocupa menos que un píxel: el borde se ensancha con lo que cambia rt de uno a otro, y no chispea
    float soft = max(0.08, fwidth(rt));
    float away = length(vEye.xy);
    float shore = max(b.z, sat((b.y * 1.1 - away) / (b.y * 0.2))) * (1.0 - smoothstep(SHORE_NEAR, SHORE_FAR, b.y - away)) * (1.0 - uHigh);
    float over = (1.0 - smoothstep(b.x - soft, b.x + soft, rt)) * shore;
    vec3 own = uBankColor * (0.45 + 0.8 * sat(rt / max(b.x, 0.01)));
    vec3 bank = mix(up, mix(own, uFogColor, b.w), over);
    if (uMirOn * shore > 0.0) {
        // El reflejo, como si estuviera a 11 m del agua: cada ojo mira su punto, y la imagen queda dentro y no pegada encima.
        // Lo que la cámara no llega a ver (los lados, o al girar deprisa) se queda con la silueta
        highp vec3 to = vFrom + vec3(r.xy, max(r.z, 0.0)) * 800.0;
        highp float deep = max(dot(to, uMirAhead), 1.0);
        highp vec2 at = vec2(dot(to, uMirRight), dot(to, uMirUp)) / deep;
        float in_ = sat((1.0 - abs(at.x)) * 8.0) * sat((1.0 - abs(at.y)) * 8.0) * uMirOn;
        vec4 seen = textureLod(uMirror, at * 0.5 + 0.5, 0.0) * shore;  // donde solo hay cielo, vacía
        bank = mix(bank, up * (1.0 - seen.a) + seen.rgb, in_);
    }
    up = bank;
    vec3 mirror = mix(uReflection * light, up, uOptics.y);
    // Destellos: las dos capas a la vez hacia el sol
    float glint = sat(-0.35 * dot(w.xy, uSunPos.xy) / uGlint.w) * sat(-0.35 * dot(w.zw, uSunPos.xy) / uGlint.w);
    glint = smoothstep(0.10, 0.35, glint) * edge * flat_;
    float sun = pow(max(sat(dot(r, uSunPos)), 1e-4), uOptics.x) * edge;
    vec3 c = body * murk * (1.0 - f) + mirror * f + uSunColor * sun + uGlint.rgb * glint;
    float through = (1.0 - murk) * (1.0 - f);
    float fog = uFog.y > uFog.x ? 1.0 - pow(sat((uFog.y - dist) / (uFog.y - uFog.x)), uFog.z) : 0.0;
    c = c * (1.0 - fog) + uFogColor * fog * (1.0 - through);
    c = grade(c, sqrt(1.0 - through));   // va multiplicado por su opacidad, y la cuenta es sobre su raíz
    oColor = vec4(c, 1.0 - through);
})";

// Cielo: un cubo alrededor del ojo. Degradado del WTHR (niebla en el horizonte, cielo arriba y abajo; la misma
// fórmula que skyColorAt en src/world/weather.h), estrellas, el sol y su brillo.
const char* kSkyVs = R"(#version 300 es
layout(location=0) in vec3 aPos;
uniform mat4 uVp;
uniform vec3 uEye;
out vec3 vDir;
void main() {
    vDir = aPos;
    gl_Position = TO_EYE(uVp * vec4(EYE_OF(uEye) + aPos * 1000.0, 1.0)).xyww;  // al fondo del todo: se pinta donde no hay nada
})";

const char* kSkyFs = R"(#version 300 es
precision mediump float;
in highp vec3 vDir;
uniform vec3 uUpper, uLower, uHorizon, uFogColor;
uniform vec3 uSunPos, uSunColor;
uniform float uSunVis, uStars;
uniform highp vec3 uMoonDir, uMoonRight, uMoonUp;  // en 16 bits la luna saldría con escalones
uniform float uMoon;         // cuánto se ve la luna
uniform sampler2D uMoonTex, uMoonShadow;
//GRADE
uniform sampler2D uSunTex, uGlareTex, uStarsTex;
uniform int uHasSun, uHasGlare, uHasStars;
// Reparto de los colores con la altura, como los colores de los vértices del cielo del juego (atmosphere.nif):
// filas (seno de la elevación) con pesos de niebla, horizonte, arriba y cuánto tapa al color de abajo
uniform int uDomeN;
uniform float uDomeS[16];
uniform vec4 uDomeW[16];
out vec4 oColor;
void main() {
    highp vec3 d = normalize(vDir);
    vec3 c;
    if (uDomeN > 1) {
        int i = 0;
        for (int k = 0; k < 15; ++k)
            if (k + 1 < uDomeN && uDomeS[k + 1] < d.z) i = k + 1;
        int j = min(i + 1, uDomeN - 1);
        float t = j == i ? 0.0 : clamp((d.z - uDomeS[i]) / max(uDomeS[j] - uDomeS[i], 1e-4), 0.0, 1.0);
        vec4 w = mix(uDomeW[i], uDomeW[j], t);
        vec3 top = (uFogColor * w.x + uHorizon * w.y + uUpper * w.z) / max(w.x + w.y + w.z, 1e-3);
        c = mix(uLower, top, w.w);
    } else {
        float band = smoothstep(0.0, 0.05, abs(d.z));
        vec3 h = mix(uFogColor, uHorizon, band);
        c = d.z >= 0.0 ? mix(h, uUpper, smoothstep(0.0, 0.5, d.z)) : mix(h, uLower, smoothstep(0.0, -0.3, d.z));
    }
    if (uHasStars == 1 && uStars > 0.0 && d.z > 0.0) {
        vec2 st = d.xy / (1.0 + d.z) * 2.0;
        c += texture(uStarsTex, st).rgb * uStars * smoothstep(0.0, 0.25, d.z);
    }
    if (uMoon > 0.0) {
        highp float facing = dot(d, uMoonDir);
        if (facing > 0.9) {
            highp vec2 p = vec2(dot(d, uMoonRight), -dot(d, uMoonUp)) / (facing * MOON_HALF) * 0.5 + 0.5;
            if (all(greaterThan(p, vec2(0.0))) && all(lessThan(p, vec2(1.0)))) {
                // Su sombra, del color del cielo de arriba, tapa las estrellas; encima, la parte iluminada suma luz (en
                // gamma, como en el juego)
                c = mix(c, uUpper, texture(uMoonShadow, p).a * min(uMoon, uStars));
                vec4 m = texture(uMoonTex, p);
                c = sqrt(c) + sqrt(m.rgb) * m.a * uMoon;
                c *= c;
            }
        }
    }
    if (uSunVis > 0.0) {
        vec3 r = normalize(cross(uSunPos, vec3(0.0, 0.0, 1.0)));
        vec3 u = cross(r, uSunPos);
        float facing = dot(d, uSunPos);
        if (facing > 0.0) {
            vec2 p = vec2(dot(d, r), dot(d, u)) / facing;  // plano tangente al cielo en el sol
            if (uHasGlare == 1) {
                vec2 g = p / 0.5 * 0.5 + 0.5;
                if (all(greaterThan(g, vec2(0.0))) && all(lessThan(g, vec2(1.0))))
                {
                    // El brillo va por su alfa: fuera del halo el color de la textura no es negro (rosa en
                    // sunglare.dds) y se veía un cuadrado alrededor del sol
                    vec4 gt = texture(uGlareTex, g);
                    c += gt.rgb * gt.a * uSunColor * 0.5 * uSunVis;
                }
            }
            vec2 q = p / 0.12 * 0.5 + 0.5;
            if (all(greaterThan(q, vec2(0.0))) && all(lessThan(q, vec2(1.0)))) {
                vec4 s = uHasSun == 1 ? texture(uSunTex, q) : vec4(1.0, 1.0, 1.0, step(length(q - 0.5), 0.25));
                c = mix(c, s.rgb * uSunColor * 1.5, s.a * uSunVis);
            }
        }
    }
    oColor = vec4(grade(c, 1.0), 1.0);
})";

// Nubes: las capas de meshes\sky\clouds.nif alrededor del ojo, con la textura y el color de la capa del WTHR
const char* kCloudVs = R"(#version 300 es
layout(location=0) in vec3 aPos;
layout(location=1) in vec2 aUv;
layout(location=2) in vec4 aCol;
uniform mat4 uVp;
uniform vec3 uEye;
uniform float uScroll;
out vec2 vUv;
out float vA;
void main() {
    vUv = aUv + vec2(uScroll, 0.0);
    vA = aCol.a;
    gl_Position = TO_EYE(uVp * vec4(EYE_OF(uEye) + aPos * 2.0, 1.0)).xyww;  // al fondo, como el cielo
})";

const char* kCloudFs = R"(#version 300 es
precision mediump float;
in vec2 vUv;
in float vA;
uniform sampler2D uTex;
uniform vec3 uColor;
uniform float uAlpha;
//GRADE
out vec4 oColor;
void main() {
    vec4 t = texture(uTex, vUv);
    vec3 c = t.rgb * uColor;
    oColor = vec4(grade(c, 1.0), t.a * vA * uAlpha);
})";

// La ballena de origami: el papel se mueve como whaleSwim y la cifra cae donde dice whalePaint (src/world/whale.cpp)
const char* kWhaleVs = R"(#version 300 es
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNrm;
layout(location=2) in vec2 aUv;
uniform mat4 uVp;
uniform mat4 uModel;
uniform vec3 uEye;
uniform highp float uTime;
out vec2 vUv;
out highp vec2 vPaint;
out float vSide;
out vec3 vNrm;
out highp float vDist;
void main() {
    float w = uTime * 0.571199;
    float tail = clamp(0.12 - aPos.x, 0.0, 0.7), fin = clamp(abs(aPos.y) - 0.10, 0.0, 0.25) * smoothstep(-0.05, 0.10, aPos.x);
    vec3 p = aPos;
    p.z += 0.22 * tail * tail * sin(w + aPos.x * 3.0) + 0.45 * fin * sin(w * 0.5);
    float side = aNrm.y > 0.0 ? 1.0 : -1.0;
    vPaint = vec2(side * (-0.035 - aPos.x) / 0.135714 + 0.5, 0.5 - (aPos.z - 0.190) / 0.19);
    vSide = abs(aNrm.y);
    vUv = aUv;
    vNrm = mat3(uModel) * aNrm;
    vec4 world = uModel * vec4(p, 1.0);
    vDist = length(world.xyz - uEye);
    gl_Position = TO_EYE(uVp * world);
})";

const char* kWhaleFs = R"(#version 300 es
precision mediump float;
in vec2 vUv;
in highp vec2 vPaint;
in float vSide;
in highp vec3 vNrm;
in highp float vDist;
uniform sampler2D uTex;
uniform sampler2D uNumber;
uniform vec3 uAmbient, uSun, uSunDir, uFogColor;
uniform highp vec3 uFog;
uniform float uAlpha;       // lo que deja ver la bruma
//GRADE
out vec4 oColor;
void main() {
    vec3 n = normalize(vNrm);
    if (!gl_FrontFacing) n = -n;
    vec3 c = texture(uTex, vUv).rgb;
    float paint = texture(uNumber, vPaint).r;
    if (any(lessThan(vPaint, vec2(0.0))) || any(greaterThan(vPaint, vec2(1.0))) || vSide < 0.05 || !gl_FrontFacing) paint = 0.0;
    c = mix(c, vec3(0.012) + 0.05 * c, paint * 0.95);
    vec3 lit = pow(min(uAmbient + uSun * max(dot(n, uSunDir), 0.0), vec3(1.0)), vec3(2.2));
    lit = max(lit, vec3(0.16, 0.18, 0.22) * (0.75 + 0.25 * n.z));
    float f = uFog.y > uFog.x ? 1.0 - pow(clamp((uFog.y - vDist) / (uFog.y - uFog.x), 0.0, 1.0), uFog.z) : 0.0;
    c = mix(c * lit, uFogColor, min(f, 0.35));  // con un tiempo muy cerrado, la cifra se tiene que leer igual
    oColor = vec4(grade(c, 1.0), uAlpha);
})";

GLuint compileShader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        XLOGE("shader de exteriores: %s", log);
    }
    return s;
}

GLuint link(const std::string& vs, const char* fs, bool* linked = nullptr) {
    GLuint p = glCreateProgram();
    GLuint v = compileShader(GL_VERTEX_SHADER, Stereo::get().vs(vs).c_str()), f = compileShader(GL_FRAGMENT_SHADER, fs);
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetProgramInfoLog(p, sizeof(log), nullptr, log);
        XLOGE("programa de exteriores: %s", log);
    }
    if (linked) *linked = ok != 0;
    glDeleteShader(v);
    glDeleteShader(f);
    return p;
}

GLenum blendFactor(uint8_t f) {
    static const GLenum t[] = {GL_ONE, GL_ZERO, GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR, GL_DST_COLOR,
                               GL_ONE_MINUS_DST_COLOR, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA,
                               GL_ONE_MINUS_DST_ALPHA, GL_SRC_ALPHA_SATURATE};
    return f < 11 ? t[f] : GL_ONE;
}

}  // namespace

ExteriorView::~ExteriorView() { stop(); }

bool ExteriorView::init() {
    char tile[32];
    std::snprintf(tile, sizeof(tile), "%.1f", double(f3::kLandTextureTile));
    std::string tvs = kTerrainVs;
    tvs.replace(tvs.find("TILE"), 4, tile);
    terrainProg_ = link(fxgl::expand(tvs.c_str()), fxgl::expand(kTerrainFs).c_str());
    std::string ofs = kObjectFs;
    for (size_t at; (at = ofs.find("HOLE_SIDE")) != std::string::npos;) ofs.replace(at, 9, std::to_string(kHoleSide));
    bool linked = false;
    objectProg_ = link(fxgl::expand(kObjectVs), fxgl::expand(ofs.c_str()).c_str(), &linked);
    if (!linked && fxgl::magic) {
        XLOGE("exteriores: los objetos se pintan sin los efectos sobre personajes");
        fxgl::magic = false;
        glDeleteProgram(objectProg_);
        objectProg_ = link(fxgl::expand(kObjectVs), fxgl::expand(ofs.c_str()).c_str(), &linked);
    }
    if (!linked) {
        XLOGE("exteriores: los objetos se pintan sin efectos");
        glDeleteProgram(objectProg_);
        objectProg_ = link(fxgl::expand(kObjectVs, false), fxgl::expand(ofs.c_str(), false).c_str());
    }
    // El mismo sin recorte, para lo que tapa entero: con un discard, aunque no se use, la GPU no puede apuntar la
    // profundidad antes de calcular el color, y pinta lo que luego queda detrás
    std::string solid = ofs;
    for (size_t at; (at = solid.find("//CUT")) != std::string::npos;) solid.erase(at, solid.find("//END", at) + 5 - at);
    solidProg_ = link(fxgl::expand(kObjectVs, linked), fxgl::expand(solid.c_str(), linked).c_str(), &linked);
    if (!linked) {
        XLOGE("exteriores: lo que tapa entero se pinta con el programa de lo recortado");
        glDeleteProgram(solidProg_);
        solidProg_ = objectProg_;
    }
    if (fxgl::relief) {
        bool ok[3] = {};
        farTerrain_ = link(fxgl::expand(tvs.c_str(), true, false), fxgl::expand(kTerrainFs, true, false).c_str(), &ok[0]);
        farProg_[0] = link(fxgl::expand(kObjectVs, true, false), fxgl::expand(ofs.c_str(), true, false).c_str(), &ok[1]);
        farProg_[1] = link(fxgl::expand(kObjectVs, true, false), fxgl::expand(solid.c_str(), true, false).c_str(), &ok[2]);
        if (!ok[0] || !ok[1] || !ok[2]) {
            XLOGE("exteriores: lo de lejos se pinta con los programas de cerca");
            glDeleteProgram(farTerrain_), glDeleteProgram(farProg_[0]), glDeleteProgram(farProg_[1]);
            farTerrain_ = farProg_[0] = farProg_[1] = 0;
        }
    }
    std::string sfs = fxgl::expand(kSkyFs);
    sfs.replace(sfs.find("MOON_HALF"), 9, std::to_string(f3::kMoonHalf));
    skyProg_ = link(kSkyVs, sfs.c_str());
    {
        auto S = [&](const char* n) { return glGetUniformLocation(skyProg_, n); };
        su_.vp = S("uVp"); su_.eye = S("uEye"); su_.upper = S("uUpper"); su_.lower = S("uLower");
        su_.horizon = S("uHorizon"); su_.fogColor = S("uFogColor"); su_.sunPos = S("uSunPos"); su_.sunColor = S("uSunColor");
        su_.sunVis = S("uSunVis"); su_.stars = S("uStars"); su_.grade = S("uGrade"); su_.gradeOff = S("uGradeOff"); su_.hasSun = S("uHasSun");
        su_.hasGlare = S("uHasGlare"); su_.hasStars = S("uHasStars");
        su_.moon = S("uMoon"); su_.moonDir = S("uMoonDir"); su_.moonRight = S("uMoonRight"); su_.moonUp = S("uMoonUp");
        su_.domeN = S("uDomeN"); su_.domeS = S("uDomeS"); su_.domeW = S("uDomeW");
        glUseProgram(skyProg_);
        glUniform1i(S("uSunTex"), 0);
        glUniform1i(S("uGlareTex"), 1);
        glUniform1i(S("uStarsTex"), 2);
        glUniform1i(S("uMoonTex"), 3);
        glUniform1i(S("uMoonShadow"), 4);
        cloudProg_ = link(kCloudVs, fxgl::expand(kCloudFs).c_str());
        auto C = [&](const char* n) { return glGetUniformLocation(cloudProg_, n); };
        cu_.vp = C("uVp"); cu_.eye = C("uEye"); cu_.scroll = C("uScroll"); cu_.color = C("uColor");
        cu_.alpha = C("uAlpha"); cu_.grade = C("uGrade"); cu_.gradeOff = C("uGradeOff");
        glUseProgram(cloudProg_);
        glUniform1i(C("uTex"), 0);
        glUseProgram(0);
    }
    {
        const float cube[] = {-1, -1, -1, 1, -1, -1, 1, 1, -1, -1, 1, -1, -1, -1, 1, 1, -1, 1, 1, 1, 1, -1, 1, 1};
        const uint16_t idx[] = {0, 1, 2, 0, 2, 3, 4, 6, 5, 4, 7, 6, 0, 4, 5, 0, 5, 1,
                                1, 5, 6, 1, 6, 2, 2, 6, 7, 2, 7, 3, 3, 7, 4, 3, 4, 0};
        glGenVertexArrays(1, &skyVao_);
        glBindVertexArray(skyVao_);
        glGenBuffers(1, &skyVbo_);
        glBindBuffer(GL_ARRAY_BUFFER, skyVbo_);
        glBufferData(GL_ARRAY_BUFFER, sizeof(cube), cube, GL_STATIC_DRAW);
        glGenBuffers(1, &skyIbo_);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, skyIbo_);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(idx), idx, GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 12, (void*)0);
        glBindVertexArray(0);
    }
    for (const bool distant : {false, true}) {
    const GLuint prog = distant ? farTerrain_ : terrainProg_;
    if (!prog) continue;
    TerrainU& tu = distant ? tf_ : tu_;
    auto T = [&](const char* n) { return glGetUniformLocation(prog, n); };
    tu.vp = T("uVp"); tu.eye = T("uEye"); tu.ambient = T("uAmbient"); tu.sun = T("uSun"); tu.sunDir = T("uSunDir");
    tu.fogColor = T("uFogColor"); tu.fog = T("uFog"); tu.origin = T("uOrigin"); tu.layers = T("uLayers");
    tu.grade = T("uGrade"); tu.gradeOff = T("uGradeOff");
    tu.lightCount = T("uLightCount"); tu.lightPos = T("uLightPos"); tu.lightColor = T("uLightColor");
    tu.lightRadius = T("uLightRadius");
    tu.base = T("uBase");
    for (int i = 0; i < f3::kMaxLandLayers; ++i) {
        char n[8];
        std::snprintf(n, sizeof(n), "uL%d", i);
        tu.layer[i] = T(n);
    }
    }
    for (int which = 0; which < 4; ++which) {
    const GLuint prog = which == 0 ? objectProg_ : which == 1 ? solidProg_ : farProg_[which - 2];
    if (!prog) continue;
    ObjectU& ou = which == 0 ? ou_ : which == 1 ? os_ : uf_[which - 2];
    auto O = [&](const char* n) { return glGetUniformLocation(prog, n); };
    ou.vp = O("uVp"); ou.model = O("uModel"); ou.eye = O("uEye"); ou.ambient = O("uAmbient"); ou.sun = O("uSun");
    ou.sunDir = O("uSunDir"); ou.fogColor = O("uFogColor"); ou.fog = O("uFog"); ou.tex = O("uTex");
    ou.hasTex = O("uHasTex"); ou.unlit = O("uUnlit"); ou.alphaRef = O("uAlphaRef"); ou.alphaTop = O("uAlphaTop"); ou.matAlpha = O("uMatAlpha");
    ou.emissive = O("uEmissive"); ou.glow = O("uGlow"); ou.hasGlow = O("uHasGlow"); ou.additive = O("uAdditive"); ou.tint = O("uTint");
    ou.relief = O("uRelief"); ou.hasRelief = O("uHasRelief"); ou.gloss = O("uGloss");
    ou.hole = O("uHole");
    ou.grade = O("uGrade"); ou.gradeOff = O("uGradeOff");
    ou.skinned = O("uSkinned");
    BoneBuffer::link(prog);
    ou.lightCount = O("uLightCount"); ou.lightPos = O("uLightPos"); ou.lightColor = O("uLightColor");
    ou.lightRadius = O("uLightRadius");
    ou.holeBits = O("uHoleBits"); ou.holeOn = O("uHoleOn"); ou.show = O("uShow");
    ou.holeCell0 = O("uHoleCell0");
    }
    fxu_.find(objectProg_);
    fxs_.find(solidProg_);
    magicC_.find(objectProg_), magicS_.find(solidProg_);
    for (int i = 0; i < 2; ++i)
        if (farProg_[i]) fxf_[i].find(farProg_[i]);
    lampT_.find(terrainProg_);
    lampC_.find(objectProg_), lampS_.find(solidProg_);
    mirrorC_.find(objectProg_), mirrorS_.find(solidProg_);
    spotT_.find(terrainProg_), spotC_.find(objectProg_), spotS_.find(solidProg_);
    if (fxgl::relief) sunT_.find(terrainProg_), sunC_.find(objectProg_), sunS_.find(solidProg_);
    if (farTerrain_) sunTF_.find(farTerrain_), sunF_[0].find(farProg_[0]), sunF_[1].find(farProg_[1]);

    // Textura de reserva (tierra parda) para el suelo sin textura
    const uint8_t px[4] = {120, 104, 84, 255};
    glGenTextures(1, &fallbackTex_);
    glBindTexture(GL_TEXTURE_2D, fallbackTex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_SRGB8_ALPHA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);

    // Agua
    std::string wfs = fxgl::expand(kWaterFs);
    wfs.replace(wfs.find("SKY_N"), 5, std::to_string(f3::kWaterSky));
    for (size_t at; (at = wfs.find("FLAT")) != std::string::npos;) wfs.replace(at, 4, std::to_string(f3::kWaterFlatDistance));
    wfs.replace(wfs.find("SWELL_TALL"), 10, std::to_string(f3::kWaterSwellTall));
    wfs.replace(wfs.find("HIGH_A"), 6, std::to_string(f3::kHighSize[0]));
    wfs.replace(wfs.find("HIGH_B"), 6, std::to_string(f3::kHighSize[1]));
    wfs.replace(wfs.find("HIGH_TALL"), 9, std::to_string(f3::kHighTall));
    wfs.replace(wfs.find("SHORE_NEAR"), 10, std::to_string(f3::kShoreNear));
    wfs.replace(wfs.find("SHORE_FAR"), 9, std::to_string(f3::kShoreFar));
    wfs.replace(wfs.find("HEAVE_SHADE"), 11, std::to_string(f3::kHeaveShade));
    std::string wvs = kWaterVs;
    static_assert(f3::kHeaves == 3, "el shader lleva las tres a mano");
    wvs.replace(wvs.find("HEAVES"), 6, std::to_string(f3::kHeaves));
    wvs.replace(wvs.find("HEAVE_DEPTH"), 11, std::to_string(f3::kHeaveDepth));
    wvs.replace(wvs.find("HEAVE_FAR"), 9, std::to_string(f3::kHeaveFar));
    waterProg_ = link(wvs.c_str(), wfs.c_str());
    auto A = [&](const char* n) { return glGetUniformLocation(waterProg_, n); };
    wu_.vp = A("uVp"); wu_.eye = A("uEye"); wu_.scroll = A("uScroll"); wu_.uvScale = A("uUvScale");
    wu_.range = A("uRange"); wu_.shallow = A("uShallow"); wu_.deep = A("uDeep"); wu_.reflection = A("uReflection");
    wu_.optics = A("uOptics"); wu_.murk = A("uMurk"); wu_.sky = A("uSky"); wu_.ambient = A("uAmbient");
    wu_.sun = A("uSun"); wu_.sunDir = A("uSunDir"); wu_.sunPos = A("uSunPos"); wu_.sunColor = A("uSunColor");
    wu_.fogColor = A("uFogColor"); wu_.fog = A("uFog"); wu_.grade = A("uGrade"); wu_.gradeOff = A("uGradeOff");
    wu_.swell = A("uSwell"); wu_.swellUv = A("uSwellUv"); wu_.glint = A("uGlint"); wu_.heave = A("uHeave"); wu_.tall = A("uTall");
    wu_.bankColor = A("uBankColor"); wu_.mirPos = A("uMirPos"); wu_.mirAhead = A("uMirAhead");
    wu_.mirRight = A("uMirRight"); wu_.mirUp = A("uMirUp"); wu_.mirOn = A("uMirOn"); wu_.hole = A("uHole"); wu_.air = A("uAir"); wu_.high = A("uHigh");
    glUseProgram(waterProg_);
    glUniform1i(A("uWaves"), 0);
    glUniform1i(A("uBank"), 1);
    glUniform1i(A("uMirror"), 2);
    mirror_.reset(), mirrorList_.clear(), mirrorSeen_ = false;
    glGenTextures(1, &bankTex_);
    glBindTexture(GL_TEXTURE_2D, bankTex_);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA16F, f3::Skyline::kDirs, 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    bankStale_ = true;
    glUseProgram(0);

    // ¿La GPU acepta DXT en sRGB? (Quest 3: sí, GL_EXT_texture_compression_s3tc_srgb)
    GLint nExt = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &nExt);
    bool s3tc = false, srgb = false;
    for (GLint i = 0; i < nExt; ++i) {
        const char* e = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, GLuint(i)));
        if (!e) continue;
        if (!std::strcmp(e, "GL_EXT_texture_compression_s3tc")) s3tc = true;
        if (!std::strcmp(e, "GL_EXT_texture_compression_s3tc_srgb")) srgb = true;
    }
    s3tc_ = s3tc && srgb;
    XLOGI("exterior: texturas DXT %s, filtrado anisótropo %.0fx", s3tc_ ? "directas a la GPU" : "descomprimidas (la GPU no tiene S3TC sRGB)",
          double(fxgl::sharpen()));

    f3::exteriorDaylight(light_);
    sky_.setHour(12);  // sin clima aún: el mediodía fijo (el reloj de verdad empieza al abrir el mundo)
    return terrainProg_ && objectProg_;
}

void ExteriorView::start(std::shared_ptr<const f3::EsmFile> esm, std::shared_ptr<const f3::GameData> data,
                         uint32_t world, const std::string& worldName) {
    stop();
    esm_ = std::move(esm);
    data_ = std::move(data);
    error_.clear();
    active_ = true;
    wanted_ = world;
    auto e = esm_;
    // Ya abierto antes (ida y vuelta por una puerta): se reutiliza
    if (lastWorld_ && lastEsm_.lock() == esm_ && (world ? lastWorld_->formId() == world
                             : f3::BsaArchive::normalize(lastWorld_->editorId()) == f3::BsaArchive::normalize(worldName))) {
        std::promise<std::shared_ptr<const f3::Worldspace>> ready;
        ready.set_value(lastWorld_);
        opening_ = ready.get_future();
        XLOGI("exterior: mundo %s (ya indexado)", lastWorld_->editorId().c_str());
        return;
    }
    // El índice del mundo recorre todo el ESM: en otro hilo, para no congelar la imagen
    opening_ = std::async(std::launch::async, [e, world, worldName]() -> std::shared_ptr<const f3::Worldspace> {
        auto ws = std::make_shared<f3::Worldspace>();
        std::string err;
        bool ok = world ? ws->open(*e, world, &err) : ws->open(*e, worldName, &err);
        if (!ok) {
            XLOGE("exterior: %s", err.c_str());
            return nullptr;
        }
        XLOGI("exterior: mundo %s, %zu celdas", ws->editorId().c_str(), ws->cellCount());
        return ws;
    });
}

void ExteriorView::stop() {
    if (opening_.valid()) opening_.wait();
    opening_ = {};
    streamer_.reset();  // para el hilo antes de soltar nada
    for (auto& [k, c] : cells_) {
        if (onDrop && c.data) onDrop(c.data->scene);
        freeCell(c);
    }
    cells_.clear();
    uploadOrder_.clear();
    deferredUnload_.clear();
    shown_.clear();
    for (auto& [p, t] : textures_)
        if (t.id) glDeleteTextures(1, &t.id);
    textures_.clear();
    texBytes_ = 0;
    for (auto& [k, m] : models_)
        for (Shape& s : m.shapes) {
            glDeleteVertexArrays(1, &s.vao);
            glDeleteBuffers(1, &s.vbo);
            glDeleteBuffers(1, &s.ibo);
        }
    models_.clear();
    shared_.clear();
    if (world_) {
        lastWorld_ = world_;
        lastEsm_ = esm_;
    }
    sunMap_.forget(), sunList_.clear();
    wideMap_.forget(), wideList_.clear(), wideOn_ = 0;
    spotsLit_.clear();
    mirror_.forget(), mirrorList_.clear(), mirrorSeen_ = false;
    sunOn_ = 0, sunSeen_ = sunGoal_ = 1;
    world_.reset();
    centerX_ = centerY_ = 1 << 30;
    active_ = false;
}

std::vector<std::string> ExteriorView::texturePaths(const f3::ExteriorCell& c) {
    std::vector<std::string> out = c.kind != f3::ExteriorKind::Terrain ? c.scene.textures : std::vector<std::string>();
    for (const std::string& p : c.terrain.textures)
        if (std::find(out.begin(), out.end(), p) == out.end()) out.push_back(p);
    return out;
}

bool ExteriorView::readTexture(const f3::ExteriorCell& c, const std::string& path, f3::Image& out) {
    std::vector<uint8_t> buf;
    if (!data_->read(path, buf, f3::OwnTextures::side(texBytes_))) return false;
    bool terrain = std::find(c.terrain.textures.begin(), c.terrain.textures.end(), path) != c.terrain.textures.end();
    // LOD: desde lejos no se nota el detalle. Terreno lejano a 256 (512 los bloques de 4 celdas, los más
    // cercanos); el atlas de edificios, compartido por todos los bloques, a 1024.
    int maxSize = terrain ? kTerrainTexSize : objectTexSize_;
    if (c.kind == f3::ExteriorKind::LodTerrain) maxSize = c.lodLevel <= 4 ? 512 : 256;
    else if (c.kind == f3::ExteriorKind::LodObjects) maxSize = 1024;
    // El relieve, a la mitad que los colores: se nota mucho menos y son muchos
    if (f3::isReliefPath(path)) f3::decodeSceneTexture(path, buf, out, std::min(maxSize, 512));
    // Con S3TC en la GPU (las Quest 3 lo tienen) los DXT se suben tal cual: 4 a 8 veces menos memoria que
    // RGBA y sin descomprimir en la CPU. Si no, se descomprimen.
    else if (!s3tc_ || !f3::ddsBlocks(buf.data(), buf.size(), out, maxSize)) f3::decodeDds(buf.data(), buf.size(), out, maxSize);
    return out.width > 0;
}

void ExteriorView::prepare(f3::ExteriorCell& c) {
    std::vector<std::string> paths = texturePaths(c);
    c.images.assign(paths.size(), f3::Image());
    for (size_t i = 0; i < paths.size(); ++i)
        if (shared_.claim(paths[i])) readTexture(c, paths[i], c.images[i]);  // si no, ya la tiene otra celda
    if (fxgl::relief) f3::buildCover(c);
}

void ExteriorView::update(const float player[3]) {
    if (!active_) return;
    const double t0 = nowMs();
    struct Measure {  // al salir, se apunta lo que ha tardado
        Perf& p;
        double t;
        ~Measure() { p.add(nowMs() - t); }
    } measure{perfUpdate_, t0};
    if (!world_) {
        if (!opening_.valid()) return;
        if (opening_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        world_ = opening_.get();
        if (!world_) {
            error_ = "no se pudo abrir el espacio de mundo";
            XLOGE("%s", error_.c_str());
            active_ = false;  // se queda en la pantalla de carga; el registro dice por qué
            return;
        }
        openSky();
        streamer_ = std::make_unique<f3::ExteriorStreamer>(esm_, data_, world_, kObjectRadius, kTerrainRadius,
                                                            [this](f3::ExteriorCell& c) { prepare(c); },
                                                            kLodCells, kLodObjectCells);
        if (hurry_) streamer_->sceneryFirst();
    }
    int cx = f3::cellCoord(player[0]), cy = f3::cellCoord(player[1]);
    if (cx != skyCellX_ || cy != skyCellY_) {
        // Tiempo atmosférico de la región de la celda (al pasar de una región a otra cambia, con transición)
        const bool jump = skyCellX_ == 1 << 30 || std::max(std::abs(cx - skyCellX_), std::abs(cy - skyCellY_)) > 2;  // un viaje rápido, o recién llegado
        skyCellX_ = cx;
        skyCellY_ = cy;
        const f3::Worldspace::CellInfo* ci = world_->cell(cx, cy);
        if (ci && ci->cell) sky_.setRegionWeathers(f3::cellWeathers(*esm_, *ci->cell), jump);
        else sky_.setRegionWeathers({}, jump);
    }
    f3::FlightView view;
    view.on = flying_;
    if (flying_) {
        // Bajo urge lo cercano; alto, lo de delante, que lo de debajo no se ve
        float ground = 0;
        const float over = terrainHeight(player[0], player[1], ground) ? player[2] - ground : 0;
        high_ = over > (high_ ? f3::FlightView::kLow : f3::FlightView::kHigh);
        view.high = high_, view.aim(player, flyYaw_, flyTurn_);
    } else {
        high_ = false;
    }
    const int sector = flying_ ? view.sector() + (high_ ? f3::FlightView::kSectors : 0) : -1;
    if (sector != sector_) sector_ = sector, arrived_ = true;  // mira a otro lado: urgen otras
    streamer_->fly(view);
    if (flying_) {
        // Se carga alrededor de donde estará, hasta una celda por delante: así las enteras llegan antes y no sobran detrás
        const double dt = (t0 - wasAt_) / 1000, far = std::hypot(double(player[0] - was_[0]), double(player[1] - was_[1]));
        if (dt > 0) {
            const bool jump = dt > 1 || far > 3 * f3::Vertibird::kSpeed * dt + 50;
            const float k = float(1 - std::exp(-dt / 1.5));
            for (int i : {0, 1}) speed_[i] = jump ? 0 : speed_[i] + k * (float((player[i] - was_[i]) / dt) - speed_[i]);
        }
        if (!steady_) farTiny_ = f3::FlightView::afford(farTiny_, load_, nearCalls_, std::clamp(float(dt), 0.0f, 0.1f));
        wasAt_ = t0, was_[0] = player[0], was_[1] = player[1];
        const float ahead = f3::kExteriorCellSize / f3::Vertibird::kSpeed;
        cx = std::clamp(f3::cellCoord(player[0] + speed_[0] * ahead), cx - 1, cx + 1);
        cy = std::clamp(f3::cellCoord(player[1] + speed_[1] * ahead), cy - 1, cy + 1);
    } else {
        speed_[0] = speed_[1] = 0;
    }
    if (flying_ != flew_) farTiny_ = f3::FlightView::kStart, arrived_ = true, flew_ = flying_;
    std::vector<f3::ExteriorStreamer::Unload> unloads;
    // Se vuelve a centrar al cambiar de celda y cuando llegan celdas nuevas (para soltar el terreno lejano que
    // ya tiene su celda entera)
    if (cx != centerX_ || cy != centerY_ || arrived_) {
        unloads = streamer_->center(cx, cy);
        centerX_ = cx;
        centerY_ = cy;
        arrived_ = false;
    }
    for (auto& c : streamer_->takeReady()) {
        arrived_ = true;
        uint64_t k = f3::ExteriorStreamer::jobKey(*c);
        deferredUnload_.arrived(k);
        Cell& cell = cells_[k];
        if (cell.data) freeCell(cell);  // no debería pasar
        cell = Cell();
        cell.data = std::move(c);
        uploadOrder_.push_back(k);
    }
    for (const auto& u : unloads) deferredUnload_.add(f3::ExteriorStreamer::jobKey(u.kind, u.level, u.x, u.y));
    // Descargas sin huecos: el terreno medio de una celda espera a que la celda entera esté en la GPU, y el LOD,
    // a que haya llegado y esté subido el que lo sustituye.
    bool lodBusy = streamer_->pendingLod() > 0;
    for (const auto& [k, c] : cells_)
        if (!c.uploaded && (c.data->kind == f3::ExteriorKind::LodTerrain || c.data->kind == f3::ExteriorKind::LodObjects))
            lodBusy = true;
    deferredUnload_.run([&](uint64_t k) {
        auto it = cells_.find(k);
        bool wait = false;
        if (it != cells_.end()) {
            const f3::ExteriorCell& d = *it->second.data;
            if (d.kind == f3::ExteriorKind::Terrain) {
                auto full = cells_.find(f3::ExteriorStreamer::jobKey(f3::ExteriorKind::Objects, 0, d.x, d.y));
                wait = full != cells_.end() && !full->second.uploaded;
            } else if (d.kind == f3::ExteriorKind::LodTerrain || d.kind == f3::ExteriorKind::LodObjects) {
                wait = lodBusy;
            }
        }
        if (it != cells_.end() && !it->second.uploaded) wait = true;  // primero se termina de subir
        return wait;
    }, [&](uint64_t k) {
        auto it = cells_.find(k);
        if (it == cells_.end()) return;
        if (onDrop && it->second.data) onDrop(it->second.data->scene);
        freeCell(it->second);
        cells_.erase(it);
    });
    const double tu = nowMs();
    uploadSome();
    perfUpload_.add(nowMs() - tu);
    for (auto& [k, c] : cells_) {
        if (!c.uploaded || c.data->kind != f3::ExteriorKind::Objects) continue;
        const bool was = c.close, fresh = flying_ && c.shownAt >= tu;  // acabada de subir
        c.close = !flying_ || view.close(c.data->x, c.data->y, was && !fresh);
        if (!flying_) c.closeAt = 0;
        else if (c.close && !was) c.closeAt = fresh ? c.shownAt : nowMs();
    }
    updateHoles();
    // Cada ~10 s (a 72-90 fps), cifras de carga y posición, para el registro
    if (frames_ % 400 == 0) checkGround();
    if (++frames_ % 800 == 0)
        XLOGI("%s; jugador en (%.0f, %.0f, %.0f), celda %d,%d", stats().c_str(), double(player[0]), double(player[1]),
              double(player[2]), cx, cy);
    if (frames_ % 800 == 0 && flying_) XLOGI("volando: %zu llamadas de objetos, y lo lejano se pinta desde %.3f (gráfica al %.0f %%)", nearCalls_, farTiny_, load_ * 100);
    if (frames_ % 800 == 0) {
        // Tiempos de CPU del exterior en el hilo de pintar (draw: por ojo) y llamadas de pintado por ojo
        XLOGI("exterior, ms de CPU (media/máx.): update %.2f/%.1f (subidas %.2f/%.1f), animate %.2f/%.1f, draw por ojo "
              "%.2f/%.1f; %zu llamadas de pintado por ojo (máx. %zu); %zu mil triángulos, %zu mil con los programas de lejos",
              perfUpdate_.avg(), perfUpdate_.max, perfUpload_.avg(), perfUpload_.max, perfAnimate_.avg(), perfAnimate_.max,
              perfDraw_.avg(), perfDraw_.max, drawPasses_ ? drawCalls_ / drawPasses_ : size_t(0), mostCalls_, triangles_ / std::max<size_t>(1, drawPasses_) / 1000,
              plainTriangles_ / std::max<size_t>(1, drawPasses_) / 1000);
        triangles_ = plainTriangles_ = 0;
        if (perfCover_.n) XLOGI("lo que tapan los edificios o la cabina: %.2f ms de media y %.1f como mucho, en %u de %zu veces; %zu llamadas de pintado menos por ojo, con %d y %d triángulos",
                                perfCover_.avg(), perfCover_.max, perfCover_.n, drawPasses_, covered_ / perfCover_.n, cover_[0].triangles(), cover_[1].triangles());
        perfCover_ = Perf(), covered_ = 0;
        if (sunMap_.ready()) XLOGI("sombras del sol: %zu objetos en %d trozos, %.2f ms de media y %.1f como mucho; al jugador le da el %.0f %%; aligeradas el %d %% del rato", sunList_.size(), sunMap_.pieces, perfSun_.avg(), perfSun_.max, 100 * double(sunSeen_), 100 * sunLight_ / std::max(1, sunFrames_));
        if (wideMap_.ready()) XLOGI("sombras lejanas del sol: %zu objetos y %ld triángulos en %d trozos, hasta %.0f m; %d mapas hechos", wideList_.size(), wideTris_, wideMap_.pieces, double(f3::SunShadow::kWide / 70), wideMade_);
        wideMade_ = 0;
        perfSun_ = Perf(), sunFrames_ = sunLight_ = 0;
        perfUpdate_ = perfUpload_ = perfAnimate_ = perfDraw_ = Perf();
        drawCalls_ = drawPasses_ = mostCalls_ = 0;
    }
}

// Rectángulo de celdas alrededor del centro que ya está entero en la GPU (para recortar el LOD encima).
// Se crece anillo a anillo mientras todas las celdas que existen estén subidas.
void ExteriorView::checkGround() {
    if (!world_ || !streamer_ || streamer_->pending() || !uploadOrder_.empty()) return;
    int bare = 0, x = 0, y = 0;
    for (int dy = -kTerrainRadius; dy <= kTerrainRadius; ++dy)
        for (int dx = -kTerrainRadius; dx <= kTerrainRadius; ++dx) {
            const f3::Worldspace::CellInfo* ci = world_->cell(centerX_ + dx, centerY_ + dy);
            if (!ci || !ci->land) continue;
            bool up = false;
            for (auto kind : {f3::ExteriorKind::Objects, f3::ExteriorKind::Terrain}) up = up || cells_.count(f3::ExteriorStreamer::jobKey(kind, 0, centerX_ + dx, centerY_ + dy));
            if (!up) ++bare, x = centerX_ + dx, y = centerY_ + dy;
        }
    if (bare != bare_ && bare) XLOGI("suelo: faltan %d celdas alrededor de %d,%d, la última %d,%d", bare, centerX_, centerY_, x, y);
    bare_ = bare;
}

void ExteriorView::updateHoles() {
    auto ring = [&](int maxR, bool objects) -> int {
        int best = -1;
        for (int r = 0; r <= maxR; ++r) {
            bool ok = true;
            for (int dy = -r; dy <= r && ok; ++dy)
                for (int dx = -r; dx <= r && ok; ++dx) {
                    if (std::max(std::abs(dx), std::abs(dy)) != r) continue;
                    int x = centerX_ + dx, y = centerY_ + dy;
                    const f3::Worldspace::CellInfo* ci = world_->cell(x, y);
                    if (!ci || (!objects && !ci->land)) continue;  // no hay nada que esperar
                    auto full = cells_.find(f3::ExteriorStreamer::jobKey(f3::ExteriorKind::Objects, 0, x, y));
                    bool up = full != cells_.end() && full->second.uploaded;
                    if (!up && !objects) {
                        auto t = cells_.find(f3::ExteriorStreamer::jobKey(f3::ExteriorKind::Terrain, 0, x, y));
                        up = t != cells_.end() && t->second.uploaded;
                    }
                    ok = up;
                }
            if (!ok) break;
            best = r;
        }
        return best;
    };
    auto rect = [&](int r, float out[4]) {
        if (r < 0) { out[0] = out[1] = 1; out[2] = out[3] = 0; return; }  // vacío
        out[0] = float(centerX_ - r) * f3::kExteriorCellSize;
        out[1] = float(centerY_ - r) * f3::kExteriorCellSize;
        out[2] = float(centerX_ + r + 1) * f3::kExteriorCellSize;
        out[3] = float(centerY_ + r + 1) * f3::kExteriorCellSize;
    };
    if (!world_) return;
    rect(ring(kTerrainRadius, false), holeTerrain_);
    // Edificios lejanos: se quitan celda a celda, en cuanto los objetos de esa celda están en la GPU. (Con un
    // rectángulo, una sola celda que tardase dejaba el LOD encima de todo y la carretera se veía doble.)
    for (int& row : holeBits_) row = 0;
    for (int dy = 0; dy < kHoleSide; ++dy)
        for (int dx = 0; dx < kHoleSide; ++dx) {
            auto it = cells_.find(f3::ExteriorStreamer::jobKey(f3::ExteriorKind::Objects, 0, centerX_ - kTerrainRadius + dx,
                                                               centerY_ - kTerrainRadius + dy));
            if (it != cells_.end() && it->second.uploaded && it->second.close && std::min(age(it->second), since(it->second.closeAt)) >= f3::FlightView::kFade) holeBits_[dy] |= 1 << dx;
        }
}

GLuint ExteriorView::acquireTex(const f3::ExteriorCell& c, const std::string& path, const f3::Image* img) {
    shared_.take(path);
    auto it = textures_.find(path);
    if (it != textures_.end()) return it->second.id;
    // La celda que la traía no ha llegado a ponerse: se lee aquí, que en blanco se quedaría para siempre
    f3::Image late;
    if ((!img || img->width <= 0) && readTexture(c, path, late)) {
        img = &late;
        XLOGI("textura leída a última hora: %s", path.c_str());
    }
    Tex t;
    if (img) t.id = fxgl::uploadTexture(*img, &t.bytes);
    texBytes_ += t.bytes;
    textures_[path] = t;
    return t.id;
}

void ExteriorView::releaseTex(const std::string& path, bool put) {
    if (!shared_.leave(path, put)) return;
    auto it = textures_.find(path);
    if (it == textures_.end()) return;
    if (it->second.id) glDeleteTextures(1, &it->second.id);
    texBytes_ -= it->second.bytes;
    textures_.erase(it);
}

float ExteriorView::since(double at) { return at > 0 ? float(nowMs() - at) / 1000 : 1e6f; }

bool ExteriorView::uploadTimeLeft() const { return !uploadedAny_ || nowMs() < uploadDeadline_; }

void ExteriorView::uploadSome() {
    uploadDeadline_ = nowMs() + (hurry_ ? kHurryMs : kUploadMs);
    uploadedAny_ = false;
    while (!uploadOrder_.empty() && uploadTimeLeft()) {
        auto it = cells_.find(uploadOrder_.front());
        if (it == cells_.end() || it->second.uploaded) {
            uploadOrder_.erase(uploadOrder_.begin());
            continue;
        }
        if (!uploadCell(it->second)) break;  // sin tiempo: el siguiente fotograma
        uploadOrder_.erase(uploadOrder_.begin());
    }
}

// Los modelos de la celda que aún no están en la GPU. false: no ha dado tiempo a todos
bool ExteriorView::uploadModels(Cell& c) {
    const f3::ExteriorCell& d = *c.data;
    const f3::CellScene& sc = d.scene;
    if (d.kind != f3::ExteriorKind::Terrain) {
        c.models.resize(sc.models.size(), nullptr);
        std::vector<char> isTerrain(sc.models.size(), 0);
        if (d.terrainPlacement >= 0) isTerrain[size_t(sc.placements[size_t(d.terrainPlacement)].model)] = 1;
        while (c.modelUp < sc.models.size()) {
            size_t mi = c.modelUp;
            if (isTerrain[mi]) { ++c.modelUp; continue; }
            const std::string& key = mi < sc.modelKeys.size() ? sc.modelKeys[mi] : std::string();
            auto it = key.empty() ? models_.end() : models_.find(key);
            if (it != models_.end()) {
                ++it->second.refs;
                c.models[mi] = &it->second;
                ++c.modelUp;
                continue;
            }
            if (!uploadTimeLeft()) return false;
            uploadedAny_ = true;
            Model m;
            m.refs = 1;
            const f3::NifModel& nm = sc.models[mi];
            bool animated = mi < sc.modelRig.size() && sc.modelRig[mi] >= 0;
            for (size_t si = 0; si < nm.shapes.size(); ++si) {
                const f3::NifShape& s = nm.shapes[si];
                size_t nv = s.positions.size() / 3;
                if (!nv || s.indices.empty()) continue;
                if (f3::isWaterShape(s)) continue;  // charcos y estanques: van con el agua de la celda (uploadWater)
                // Personaje con esqueleto animado: la piel se hace en la GPU si cabe en la paleta (64 huesos)
                bool gpuSkin = animated && s.skinned && !s.skin.bones.empty() && s.skin.bones.size() <= 64 &&
                               s.rawPositions.size() == s.positions.size() && s.skin.vBone.size() == nv * 4 &&
                               s.skin.vWeight.size() == nv * 4;
                const std::vector<float>& pos = gpuSkin ? s.rawPositions : s.positions;
                const std::vector<float>& nrm = gpuSkin && s.rawNormals.size() == s.positions.size() ? s.rawNormals : s.normals;
                const size_t kStride = gpuSkin ? 44 : 36;  // + huesos y pesos (bytes)
                std::vector<uint8_t> v(nv * kStride, 0);
                const float up[3] = {0, 0, 1};
                const uint8_t white[4] = {255, 255, 255, 255};
                // El alfa de los colores de vértice solo cuenta si el shader lo pide (bit Vertex_Alpha). Si no, en
                // piezas como las carreteras rotas el recorte por alfa tiraba la cara de abajo entera.
                bool vertexAlpha = s.shaderFlags < 0 || (s.shaderFlags & 0x8);
                for (size_t i = 0; i < nv; ++i) {
                    uint8_t* o = &v[i * kStride];
                    std::memcpy(o, &pos[i * 3], 12);
                    std::memcpy(o + 12, nrm.size() >= (i + 1) * 3 ? &nrm[i * 3] : up, 12);
                    if (s.uvs.size() >= (i + 1) * 2) std::memcpy(o + 24, &s.uvs[i * 2], 8);
                    std::memcpy(o + 32, s.colors.size() >= (i + 1) * 4 ? &s.colors[i * 4] : white, 4);
                    if (!vertexAlpha) o[35] = 255;
                    if (gpuSkin)
                        for (int q = 0; q < 4; ++q) {
                            float wt = std::max(0.0f, s.skin.vWeight[i * 4 + q]);
                            o[36 + q] = wt > 0 ? uint8_t(s.skin.vBone[i * 4 + q]) : 0;
                            o[40 + q] = uint8_t(std::lround(std::min(wt, 1.0f) * 255.0f));
                        }
                }
                Shape g;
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
                if (gpuSkin) {
                    glEnableVertexAttribArray(4);
                    glVertexAttribPointer(4, 4, GL_UNSIGNED_BYTE, GL_FALSE, kStride, (void*)36);
                    glEnableVertexAttribArray(5);
                    glVertexAttribPointer(5, 4, GL_UNSIGNED_BYTE, GL_TRUE, kStride, (void*)40);
                }
                glBindVertexArray(0);
                g.skinned = gpuSkin;
                g.count = GLsizei(s.indices.size());
                int ti = si < sc.shapeTexture[mi].size() ? sc.shapeTexture[mi][si] : -1;
                if (ti >= 0) {
                    auto t = textures_.find(sc.textures[size_t(ti)]);
                    if (t != textures_.end()) g.tex = t->second.id;
                }
                if (!s.glow.empty()) {
                    auto t = textures_.find(s.glow);
                    if (t != textures_.end()) g.glow = t->second.id;
                }
                if (!s.relief.empty() && !s.unlit) {
                    auto t = textures_.find(s.relief);
                    if (t != textures_.end()) g.relief = t->second.id, g.gloss = s.gloss, g.mirror = fxgl::Mirrors::get().want(s);
                }
                // Con mezcla y recorte a la vez (muy común en Fallout 3: rejillas, bordes rotos, hojas), se pinta como
                // opaca recortada: escribe profundidad y no depende del orden. Si no, lo de detrás podía taparla.
                g.hair = s.hair;
                g.blend = s.alphaBlend && (!s.alphaTest || s.unlit);
                g.glass = g.blend && s.glass();
                if (g.blend) g.parts = s.parts, g.alone = s.alone, std::copy(s.center, s.center + 3, g.center);
                g.fx = fxgl::ShapeFx(s);
                g.src = blendFactor(s.blendSrc);
                g.dst = blendFactor(s.blendDst);
                if (s.alphaTest) g.alphaRef = s.alphaRef / 255.0f;
                else if (s.alphaBlend) g.alphaRef = 0.004f;
                g.unlit = s.unlit;
                g.decal = s.decal();
                g.doubleSided = s.doubleSided || (s.alphaBlend && !s.hair && !s.pane);  // el pelo trae sus dos caras hechas
                g.shadow = !gpuSkin && f3::SunShadow::casts(s) && f3::SunShadow::casts(key);
                m.hasShadow = m.hasShadow || g.shadow;
                for (int k = 0; k < 3; ++k) g.emissive[k] = f3::brightEmissive(s.emissive[k]);
                g.matAlpha = s.materialAlpha;
                m.alone += g.blend && g.alone;
                (g.hair ? m.hasHair : g.blend ? m.hasBlend : g.solid() ? m.hasSolid : m.hasCut) = true;
                g.shape = int(si);
                m.shapes.push_back(g);
            }
            if (key.empty()) {
                // Sin clave no se puede compartir: se guarda con una única
                char k[64];
                std::snprintf(k, sizeof(k), "#%p:%zu", static_cast<void*>(&c), mi);
                c.models[mi] = &(models_[k] = std::move(m));
            } else {
                c.models[mi] = &(models_[key] = std::move(m));
            }
            ++c.modelUp;
        }
    }
    return true;
}

bool ExteriorView::uploadCell(Cell& c) {
    f3::ExteriorCell& d = *c.data;
    if (c.texPaths.empty() && c.texUp == 0) c.texPaths = texturePaths(d);
    while (c.texUp < c.texPaths.size()) {
        const f3::Image* img = c.texUp < d.images.size() ? &d.images[c.texUp] : nullptr;
        bool heavy = img && img->width > 0;
        if (heavy && !uploadTimeLeft()) return false;
        acquireTex(d, c.texPaths[c.texUp], img);
        if (heavy) uploadedAny_ = true;
        ++c.texUp;
    }
    d.images.clear();
    d.images.shrink_to_fit();
    if (!c.terrainUp) {
        if (d.hasLand && !uploadTimeLeft()) return false;
        if (d.hasLand) uploadTerrain(c), uploadedAny_ = true;
        c.terrainUp = true;
        // Luces que tocan al terreno: las más fuertes de la celda (color · radio)
        std::vector<std::pair<float, int>> cand;
        for (size_t li = 0; li < d.scene.lights.size(); ++li) {
            const f3::PointLight& L = d.scene.lights[li];
            cand.push_back({(L.color[0] + L.color[1] + L.color[2]) * L.radius, int(li)});
        }
        std::sort(cand.rbegin(), cand.rend());
        c.terrainLightCount = int(std::min<size_t>(cand.size(), f3::kMaxLightsPerObject));
        for (int i = 0; i < c.terrainLightCount; ++i) c.terrainLights[i] = cand[size_t(i)].second;
    }
    if (!uploadModels(c)) return false;
    uploadWater(c);
    c.uploaded = true;
    c.shownAt = flying_ && !hurry_ ? nowMs() : 0;
    bankStale_ = true;
    if (d.kind == f3::ExteriorKind::Objects) {
        shown_.push_back({d.x, d.y});
        if (onArea) onArea(d.scene, d.collision, true);
    }
    return true;
}

void ExteriorView::uploadTerrain(Cell& c) {
    const f3::TerrainChunk& t = c.data->terrain;
    // Por cuadrante, sus 17x17 vértices: posición (mundo), normal (bytes con signo), color y 6 opacidades
    constexpr size_t kStride = 28;
    constexpr int kQv = f3::kQuadSide * f3::kQuadSide;
    std::vector<uint8_t> v(size_t(4 * kQv) * kStride, 0);
    std::vector<uint16_t> idx;
    // Faldón: en los bordes de la celda, una tira que cuelga kSkirt unidades. Tapa las rendijas con el LOD de al
    // lado, que tiene menos vértices y no casa con este borde. Mismos datos que el vértice del borde, más abajo.
    constexpr float kSkirt = 384.0f;
    std::vector<uint8_t> skirt;
    std::vector<std::pair<int, std::vector<uint16_t>>> skirtIdx;  // por cuadrante, sus triángulos del faldón
    for (int q = 0; q < 4; ++q) {
        const f3::TerrainQuadrant& Q = t.quad[q];
        int c0 = (q & 1) ? f3::kQuadSide - 1 : 0, r0 = (q & 2) ? f3::kQuadSide - 1 : 0;
        for (int r = 0; r < f3::kQuadSide; ++r)
            for (int cc = 0; cc < f3::kQuadSide; ++cc) {
                int li = r * f3::kQuadSide + cc;
                int gi = (r0 + r) * f3::kLandSide + (c0 + cc);
                uint8_t* o = &v[size_t(q * kQv + li) * kStride];
                float pos[3] = {t.originX() + float(c0 + cc) * f3::kLandSpacing,
                                t.originY() + float(r0 + r) * f3::kLandSpacing, t.heights[gi]};
                std::memcpy(o, pos, 12);
                for (int k = 0; k < 3; ++k) o[12 + k] = uint8_t(int8_t(std::lround(t.normals[gi * 3 + k] * 127.0f)));
                for (int k = 0; k < 3; ++k) o[16 + k] = t.colors[gi * 3 + k];
                o[19] = 255;
                for (int l = 0; l < Q.layerCount && l < f3::kMaxLandLayers; ++l)
                    o[20 + l] = Q.alpha[l].size() > size_t(li) ? Q.alpha[l][size_t(li)] : 0;
            }
        for (int r = 0; r + 1 < f3::kQuadSide; ++r)
            for (int cc = 0; cc + 1 < f3::kQuadSide; ++cc) {
                const uint16_t v00 = uint16_t(q * kQv + r * f3::kQuadSide + cc), v01 = uint16_t(v00 + f3::kQuadSide);
                const uint16_t corner[4] = {v00, uint16_t(v00 + 1), v01, uint16_t(v01 + 1)};
                for (int k = 0; k < 6; ++k) idx.push_back(corner[f3::landCorners(r, cc)[k]]);
            }
        // Bordes de la celda que toca este cuadrante: sur u oeste (lado 0) o norte o este (lado 16)
        std::vector<uint16_t> si;
        const int last = f3::kQuadSide - 1;
        for (int e = 0; e < 2; ++e) {
            bool row = e == 0;  // e 0: borde sur/norte (fila fija); e 1: oeste/este (columna fija)
            int fixed = row ? ((q & 2) ? last : 0) : ((q & 1) ? last : 0);
            uint16_t first = uint16_t(4 * kQv + skirt.size() / kStride);
            for (int k = 0; k <= last; ++k) {
                int li = row ? fixed * f3::kQuadSide + k : k * f3::kQuadSide + fixed;
                const uint8_t* src = &v[size_t(q * kQv + li) * kStride];
                size_t at = skirt.size();
                skirt.insert(skirt.end(), src, src + kStride);
                float z;
                std::memcpy(&z, &skirt[at + 8], 4);
                z -= kSkirt;
                std::memcpy(&skirt[at + 8], &z, 4);
            }
            for (int k = 0; k < last; ++k) {
                int la = row ? fixed * f3::kQuadSide + k : k * f3::kQuadSide + fixed;
                int lb = row ? fixed * f3::kQuadSide + k + 1 : (k + 1) * f3::kQuadSide + fixed;
                uint16_t a = uint16_t(q * kQv + la), b = uint16_t(q * kQv + lb);
                uint16_t a2 = uint16_t(first + k), b2 = uint16_t(first + k + 1);
                // Las dos caras: se ve desde fuera sea cual sea el borde
                si.insert(si.end(), {a, b, b2, a, b2, a2, a, b2, b, a, a2, b2});
            }
        }
        skirtIdx.emplace_back(q, std::move(si));
        auto texOf = [&](int ti) -> GLuint {
            if (ti < 0) return 0;
            auto it = textures_.find(t.textures[size_t(ti)]);
            return it == textures_.end() ? 0 : it->second.id;
        };
        c.quadTex[q][0] = texOf(Q.baseTexture);
        c.quadLayers[q] = Q.layerCount;
        for (int l = 0; l < Q.layerCount; ++l) c.quadTex[q][1 + l] = texOf(Q.layerTexture[l]);
    }
    // Los índices quedan por cuadrante: su rejilla y luego su faldón, para pintarlo con las mismas texturas
    {
        std::vector<uint16_t> all;
        constexpr int kPerQuad = (f3::kQuadSide - 1) * (f3::kQuadSide - 1) * 6;
        for (int q = 0; q < 4; ++q) {
            c.quadFirst[q] = int(all.size());
            all.insert(all.end(), idx.begin() + q * kPerQuad, idx.begin() + (q + 1) * kPerQuad);
            all.insert(all.end(), skirtIdx[size_t(q)].second.begin(), skirtIdx[size_t(q)].second.end());
            c.quadCount[q] = int(all.size()) - c.quadFirst[q];
        }
        idx.swap(all);
        v.insert(v.end(), skirt.begin(), skirt.end());
    }
    glGenVertexArrays(1, &c.tVao);
    glBindVertexArray(c.tVao);
    glGenBuffers(1, &c.tVbo);
    glBindBuffer(GL_ARRAY_BUFFER, c.tVbo);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(v.size()), v.data(), GL_STATIC_DRAW);
    glGenBuffers(1, &c.tIbo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, c.tIbo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(idx.size() * 2), idx.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, kStride, (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_BYTE, GL_TRUE, kStride, (void*)12);
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, kStride, (void*)16);
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, kStride, (void*)20);
    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 2, GL_UNSIGNED_BYTE, GL_TRUE, kStride, (void*)24);
    glBindVertexArray(0);
}

void ExteriorView::uploadWater(Cell& c) {
    for (f3::WaterSurface& s : c.data->water) {
        Water w;
        w.surface = &s;
        w.waves = waves(*s.look);
        w.count = GLsizei(s.indices.size());
        glGenVertexArrays(1, &w.vao);
        glBindVertexArray(w.vao);
        glGenBuffers(1, &w.vbo);
        glBindBuffer(GL_ARRAY_BUFFER, w.vbo);
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(s.vertices.size() * 4), s.vertices.data(), GL_STATIC_DRAW);
        glGenBuffers(1, &w.ibo);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, w.ibo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(s.indices.size() * 4), s.indices.data(), GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 16, (void*)0);
        glBindVertexArray(0);
        s.vertices = {};
        s.indices = {};
        c.water.push_back(w);
    }
}

// Olas de un tipo de agua (se quedan para siempre: son pocos tipos)
ExteriorView::Waves ExteriorView::waves(const f3::WaterLook& look) {
    auto [it, fresh] = waves_.try_emplace(&look);
    Waves& w = it->second;
    if (!fresh) return w;
    const f3::WaterWaves& ww = f3::waterPattern();
    w.range = ww.range * f3::waterSteepness(look);
    for (const auto& [l, o] : waves_)  // la textura es la misma para todas
        if (o.tex) { w.tex = o.tex; return w; }
    glGenTextures(1, &w.tex);
    glBindTexture(GL_TEXTURE_2D, w.tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, ww.size[0], ww.size[1], 0, GL_RGBA, GL_UNSIGNED_BYTE, ww.rgba.data());
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    return w;
}

// La silueta que refleja el agua: un trozo por fotograma (da la vuelta en ocho); entera al cambiar las celdas
void ExteriorView::updateBank(const float eye[3]) {
    const int cx = f3::cellCoord(eye[0]), cy = f3::cellCoord(eye[1]);
    const bool all = bankStale_ || cx != bankX_ || cy != bankY_;
    if (bankTime_ == waterTime_) return;  // el otro ojo: usa la misma, aunque caiga en la celda de al lado
    const float dt = bankTime_ < 0 ? 0.0f : float(waterTime_ - bankTime_);
    bankTime_ = waterTime_;
    if (all) {
        bankStale_ = false, bankX_ = cx, bankY_ = cy;
        bank_.begin(cx, cy);
        for (const auto& [k, c] : cells_)
            if (c.uploaded && c.data) bank_.add(*c.data);
    }
    bank_.march(eye, sky_.state(), all ? f3::Skyline::kDirs : f3::Skyline::kDirs / 8, dt);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, bankTex_);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, f3::Skyline::kDirs, 1, GL_RGBA, GL_FLOAT, bank_.dirs());
    glActiveTexture(GL_TEXTURE0);
}

void ExteriorView::drawWater(const float vp[16], const float eye[3], const EyesFrustum& fr) {
    const f3::SkyState& sky = sky_.state();
    bool ready = false;
    // Primero la lejana. No tiene fondo detrás, así que deja su profundidad: SpaceWarp saca de ahí cuánto se mueve
    for (const bool far : {true, false})
    for (const auto& [k, c] : cells_) {
        if (!c.uploaded) continue;
        for (const Water& w : c.water) {
            const f3::WaterSurface& s = *w.surface;
            if (s.far != far) continue;
            if (s.placement >= 0 && c.data->scene.placements[size_t(s.placement)].hidden) continue;
            if (!fr.sphere(s.center, s.radius)) continue;
            if (!ready) {
                ready = true;
                updateBank(eye);
                glUseProgram(waterProg_);
                glActiveTexture(GL_TEXTURE1);
                glBindTexture(GL_TEXTURE_2D, bankTex_);
                glActiveTexture(GL_TEXTURE0);
                float lit[3], own[3];
                f3::bankLight(sky, lit);
                for (int i = 0; i < 3; ++i) own[i] = f3::kBankColor[i] * lit[i];
                float heave[f3::kHeaves][3];
                for (int i = 0; i < f3::kHeaves; ++i) f3::waterHeave(i, waterTime_, heave[i]);
                glUniform3fv(wu_.heave, f3::kHeaves, heave[0]);
                glUniform3f(wu_.tall, f3::kHeave[0].tall, f3::kHeave[1].tall, f3::kHeave[2].tall);
                glUniform3fv(wu_.bankColor, 1, own);
                const fxgl::MirrorEye& m = mirror_.now();
                glUniform3fv(wu_.mirPos, 1, m.pos), glUniform3fv(wu_.mirAhead, 1, m.ahead);
                glUniform3fv(wu_.mirRight, 1, m.right), glUniform3fv(wu_.mirUp, 1, m.up);
                mirror_.bind(2);
                // Para la próxima imagen: el ojo y hacia dónde mira (mirando muy abajo vale lo de antes)
                const float len = std::sqrt(vp[3] * vp[3] + vp[7] * vp[7] + vp[11] * vp[11]), flat = std::hypot(vp[3], vp[7]);
                if (flat > 0.3f * len) mirrorWay_[0] = vp[3] / flat, mirrorWay_[1] = vp[7] / flat;
                std::memcpy(mirrorEye_, eye, sizeof mirrorEye_);
                mirrorNear_ = 1e30f;
                glUniformMatrix4fv(wu_.vp, 1, GL_FALSE, vp);
                glUniform3fv(wu_.eye, 1, eye);
                float colors[f3::kWaterSky][3];
                f3::waterSky(sky, colors);
                glUniform3fv(wu_.sky, f3::kWaterSky, colors[0]);
                glUniform3fv(wu_.ambient, 1, sky.ambientG);
                glUniform3fv(wu_.sun, 1, sky.sunlightG);
                glUniform3fv(wu_.sunDir, 1, sky.sunDir);
                glUniform3fv(wu_.sunPos, 1, sky.sunPos);
                glUniform3f(wu_.sunColor, sky.sunColor[0] * sky.sunVisible, sky.sunColor[1] * sky.sunVisible,
                            sky.sunColor[2] * sky.sunVisible);
                glUniform3fv(wu_.fogColor, 1, sky.fogColor);
                glUniform3f(wu_.fog, sky.fogNear, sky.fogFar, sky.fogPower);
                glUniform4fv(wu_.grade, 1, sky.grade); glUniform1f(wu_.gradeOff, sky.gradeOff);
                glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                glDisable(GL_CULL_FACE);
            }
            // La cámara vale para el agua de una altura: la de la superficie más cercana
            const float above = eye[2] - s.center[2], high = f3::waterHigh(above);
            glDepthMask(far ? GL_TRUE : GL_FALSE);
            static constexpr float kNoHole[4] = {1, 1, 0, 0};
            glUniform4fv(wu_.hole, 1, far ? holeTerrain_ : kNoHole);
            glUniform1f(wu_.high, high);
            const float gap = std::hypot(s.center[0] - eye[0], s.center[1] - eye[1]) - s.radius;
            if (!far && high < 1 && gap < mirrorNear_ && above > 0) mirrorNear_ = gap, mirrorLevel_ = s.center[2], mirrorSeen_ = true;
            glUniform1f(wu_.mirOn, fxgl::relief && mirror_.ready() && std::fabs(mirror_.now().level - s.center[2]) < 4 ? mirrorOn_ : 0.0f);
            const f3::WaterLook& l = *s.look;
            float scroll[4], refl[3], air[4];
            f3::waterHighScroll(l, waterTime_, air);
            glUniform4fv(wu_.air, 1, air);
            f3::waterScroll(l, 0, waterTime_, scroll);
            f3::waterScroll(l, 1, waterTime_, scroll + 2);
            for (int i = 0; i < 3; ++i) refl[i] = std::pow(l.reflection[i], 2.2f);
            glUniform4fv(wu_.scroll, 1, scroll);
            glUniform1f(wu_.uvScale, l.uvScale);
            glUniform1f(wu_.range, w.waves.range);
            float swell[2], ux[2], uy[2], shine[3], colors[f3::kWaterSky][3];
            f3::waterSwell(l, waterTime_, swell);
            f3::waterSwellUv(l, 1, 0, ux), f3::waterSwellUv(l, 0, 1, uy);
            glUniform2fv(wu_.swell, 1, swell);
            glUniform4f(wu_.swellUv, ux[0], uy[0], ux[1], uy[1]);
            f3::waterSky(sky, colors);
            for (int i = 0; i < 3; ++i)
                shine[i] = sky.sunColor[i] * sky.sunVisible * f3::kWaterGlintSun + colors[1][i] * f3::kWaterGlintSky;
            glUniform4f(wu_.glint, shine[0], shine[1], shine[2], f3::waterSteepness(l));
            glUniform3fv(wu_.shallow, 1, l.shallow);
            glUniform3fv(wu_.deep, 1, l.deep);
            glUniform3fv(wu_.reflection, 1, refl);
            glUniform4f(wu_.optics, l.sunPower, l.reflectivity, l.fresnel, l.edgeStart);
            glUniform3f(wu_.murk, l.fogNear, l.fogFar, l.edgeEnd);
            glBindTexture(GL_TEXTURE_2D, w.waves.tex);
            glBindVertexArray(w.vao);
            glDrawElements(GL_TRIANGLES, w.count, GL_UNSIGNED_INT, nullptr);
            ++drawCalls_;
        }
    }
    if (ready) glUseProgram(objectProg_), glDepthMask(GL_FALSE);
}

// Lo que se refleja en el agua (water_mirror.h): un trozo por fotograma. Solo si en el anterior se ha visto agua
void ExteriorView::castMirror() {
    const bool wanted = mirrorSeen_ && mirrorNear_ < 6000;
    mirrorSeen_ = false;
    if (!fxgl::relief || !active_) return;
    if (!wanted) {
        mirror_.forget(), mirrorList_.clear(), mirrorOn_ = 0;
        return;
    }
    if (!mirror_.working()) {
        mirror_.start(mirrorEye_, mirrorWay_[0], mirrorWay_[1], mirrorLevel_);
        mirrorList_.clear(), mirrorNext_ = 0;
        if (!mirror_.working()) return;
        const fxgl::MirrorEye& at = mirror_.next();
        for (const auto& [k, c] : cells_) {
            if (!c.uploaded) continue;
            const bool full = c.data->kind == f3::ExteriorKind::Objects;
            if (!full && c.data->kind != f3::ExteriorKind::Terrain) continue;
            if (c.tVao && c.data->hasLand) {
                const f3::TerrainChunk& t = c.data->terrain;
                const float half = f3::kExteriorCellSize / 2, hz = (t.maxZ - t.minZ) / 2, center[3] = {t.originX() + half, t.originY() + half, (t.minZ + t.maxZ) / 2};
                const float r = std::sqrt(2 * half * half + hz * hz);
                if (at.sees(center, r)) mirrorList_.push_back({std::hypot(center[0] - at.pos[0], center[1] - at.pos[1]) - r, nullptr, &c, 0});
            }
            if (!full) continue;
            const auto& places = c.data->scene.placements;
            for (size_t pi = 0; pi < places.size(); ++pi) {
                const f3::Placement& p = places[pi];
                if (p.hidden || p.actor || p.radius < 60 || p.model < 0 || size_t(p.model) >= c.models.size() || !c.models[size_t(p.model)]) continue;
                const float far = std::hypot(p.center[0] - at.pos[0], p.center[1] - at.pos[1]);
                if (p.radius < far * 0.03f || !at.sees(p.center, p.radius)) continue;  // no abulta ni 3 grados
                mirrorList_.push_back({far - p.radius, c.models[size_t(p.model)], &c, pi});
            }
        }
        // De cerca a lejos: lo tapado no se pinta, y si hay demasiado se queda fuera lo lejano
        std::sort(mirrorList_.begin(), mirrorList_.end(), [](const Mirrored& a, const Mirrored& b) { return a.far < b.far; });
        mirrorTris_ = mirrorPieces_ = 0;
    }
    static constexpr float kStill[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    mirror_.begin(sky_.state());
    fxgl::DepthNudge nudge;
    long drawn = 0;
    for (size_t end = std::min(mirrorList_.size(), mirrorNext_ + kMirrorObjects); mirrorNext_ < end && drawn < kMirrorTriangles; ++mirrorNext_) {
        const Mirrored& s = mirrorList_[mirrorNext_];
        if (!s.model) {
            nudge.decal(false);
            mirror_.place(kStill);
            for (int q = 0; q < 4; ++q) {
                mirror_.draw(s.cell->tVao, s.cell->quadCount[q], size_t(s.cell->quadFirst[q]), s.cell->quadTex[q][0] ? s.cell->quadTex[q][0] : fallbackTex_, -1, true, nullptr);
                drawn += s.cell->quadCount[q] / 3;
            }
            continue;
        }
        if (s.cell->doors.shapeDeltas(int(s.placement))) continue;  // una puerta abierta
        mirror_.place(s.cell->data->scene.placements[s.placement].m);
        for (const Shape& g : s.model->shapes) {
            if (g.blend || g.hair || g.skinned || g.fx.surface) continue;
            nudge.decal(g.decal);
            mirror_.draw(g.vao, g.count, 0, g.tex ? g.tex : fallbackTex_, g.alphaRef > 0 ? g.alphaRef : -1, false, g.unlit ? g.emissive : nullptr);
            drawn += g.count / 3;
        }
    }
    mirrorTris_ += drawn, ++mirrorPieces_;
    const bool whole = mirrorNext_ >= mirrorList_.size() || mirrorTris_ > kMirrorMost;
    mirror_.end(whole);
    if (whole && ++mirrorCount_ % 200 == 1)
        XLOGI("reflejo del agua: %zu objetos, %ld triángulos en %d trozos", mirrorNext_, mirrorTris_, mirrorPieces_);
    if (mirror_.ready()) mirrorOn_ = std::min(1.0f, mirrorOn_ + 0.05f);
}

// Las sombras del sol: un trozo del mapa por fotograma, y al acabar se cambia por el anterior
void ExteriorView::castSun(const float player[3], float load) {
    load_ = load;
    if (!fxgl::relief || !active_ || !sunMap_.ok()) return;
    const double t0 = nowMs();
    sunTight_ = load > (sunTight_ ? kEase : kTight);
    ++sunFrames_, sunLight_ += sunTight_;
    sunSoft_ += std::clamp((sunTight_ ? 0.0f : f3::SunShadow::kNear) - sunSoft_, -30.0f, 30.0f);  // sin que se vea el cambio
    const f3::SkyState& sky = sky_.state();
    if (sky.sunlightG[0] + sky.sunlightG[1] + sky.sunlightG[2] < 0.03f) {  // al cambiar el sol por la luna no alumbra ninguno
        sunMap_.forget(), sunOn_ = 0;
        wideMap_.forget(), wideOn_ = 0;
        return;
    }
    if (sunMap_.ready()) {
        const float* c = sunMap_.now().center;
        if (std::hypot(player[0] - c[0], player[1] - c[1]) > f3::SunShadow::kReach * (wideMap_.ready() ? 1.0f : 0.5f)) sunMap_.forget(), sunOn_ = 0;  // ha saltado a otro sitio
    }
    if (!sunMap_.working() && (!sunMap_.ready() || sunMap_.now().stale(player, sky.sunDir, flying_ && wideMap_.ready()))) {
        sunMap_.start(player, sky.sunDir);
        sunList_.clear(), sunNext_ = 0;
        const f3::SunShadow& at = sunMap_.next();
        for (const auto& [k, c] : cells_) {
            if (!c.uploaded || c.data->kind != f3::ExteriorKind::Objects) continue;
            const auto& places = c.data->scene.placements;
            for (size_t pi = 0; pi < places.size(); ++pi) {
                const f3::Placement& p = places[pi];
                if (!at.takes(p) || size_t(p.model) >= c.models.size() || !c.models[size_t(p.model)] || !c.models[size_t(p.model)]->hasShadow) continue;
                sunList_.push_back({c.models[size_t(p.model)], &c, pi});
            }
        }
        std::sort(sunList_.begin(), sunList_.end(), [](const SunCaster& a, const SunCaster& b) { return a.model < b.model; });
    }
    if (farShade_) wideShadows(player, sky.sunDir);
    const bool wide = farShade_ && wideMap_.working();
    // Cada mapa es una pasada aparte: si los dos están a medias, un fotograma cada uno
    wideTurn_ = !wideTurn_ && sunMap_.ready();
    if (sunMap_.working() && !(wideTurn_ && wide)) {
        sunMap_.begin();
        const long most = !sunMap_.ready() ? kSunFirst : sunTight_ ? kSunTight : kSunTriangles;
        long drawn = 0;
        for (size_t end = std::min(sunList_.size(), sunNext_ + kSunObjects); sunNext_ < end && drawn < most; ++sunNext_) {
            const SunCaster& s = sunList_[sunNext_];
            if (s.cell->doors.shapeDeltas(int(s.placement))) continue;  // una puerta abierta
            sunMap_.place(s.cell->data->scene.placements[s.placement].m);
            for (const Shape& g : s.model->shapes)
                if (g.shadow) sunMap_.draw(g.vao, g.count, g.tex, g.alphaRef), drawn += g.count / 3;
        }
        sunMap_.end(sunNext_ >= sunList_.size());
    } else if (wide) {
        drawWide();
    }
    if (wideMap_.ready()) wideOn_ = std::min(1.0f, wideOn_ + 0.03f);
    if (sunMap_.ready()) sunOn_ = std::min(1.0f, sunOn_ + 0.05f);
    // Lo que da en el jugador: sus manos y sus armas se pintan con otro programa, sin el mapa
    if (++sunFrame_ % 9 == 0) {
        const float eye[3] = {player[0], player[1], player[2] + 90};
        sunGoal_ = 1 - sunOn_ * (1 - sunAt(eye));
    }
    sunSeen_ += std::clamp(sunGoal_ - sunSeen_, -0.06f, 0.06f);
    perfSun_.add(nowMs() - t0);
}

// El mapa ancho: lo grande que hay hasta 514 m, con los edificios lejanos. Los de verdad solo si no están también entre aquellos
void ExteriorView::wideShadows(const float player[3], const float sun[3]) {
    if (!farTerrain_ || !wideMap_.ok()) return;
    if (wideMap_.ready()) {
        const float* c = wideMap_.now().center;
        if (std::hypot(player[0] - c[0], player[1] - c[1]) > f3::SunShadow::kWide * 0.5f) wideMap_.forget(), wideOn_ = 0;
    }
    if (wideMap_.working() || (wideMap_.ready() && !wideMap_.now().stale(player, sun))) return;
    wideMap_.start(player, sun);
    wideList_.clear(), wideNext_ = 0;
    const f3::SunShadow& at = wideMap_.next();
    const auto blockOver = [&](const f3::ExteriorCell& c) {
        for (const auto& [k, b] : cells_)
            if (b.uploaded && b.data->kind == f3::ExteriorKind::LodObjects && c.x >= b.data->x && c.y >= b.data->y && c.x < b.data->x + b.data->lodLevel && c.y < b.data->y + b.data->lodLevel) return true;
        return false;
    };
    for (const auto& [k, c] : cells_) {
        if (!c.uploaded || (c.data->kind != f3::ExteriorKind::Objects && c.data->kind != f3::ExteriorKind::LodObjects)) continue;
        const bool real = c.data->kind == f3::ExteriorKind::Objects, twice = real && blockOver(*c.data);
        const auto& places = c.data->scene.placements;
        for (size_t pi = 0; pi < places.size(); ++pi) {
            const f3::Placement& p = places[pi];
            if (!at.takes(p) || (twice && ((pi < c.data->alsoFar.size() && c.data->alsoFar[pi]) || f3::SunShadow::fussy(c.data->scene.modelKeys[size_t(p.model)]))) || size_t(p.model) >= c.models.size() || !c.models[size_t(p.model)] || !c.models[size_t(p.model)]->hasShadow) continue;
            wideList_.push_back({c.models[size_t(p.model)], &c, pi});
        }
    }
    std::sort(wideList_.begin(), wideList_.end(), [](const SunCaster& a, const SunCaster& b) { return a.model < b.model; });
}

void ExteriorView::drawWide() {
    wideMap_.begin();
    const long most = sunTight_ ? kWideTight : kWideTriangles;
    long drawn = 0;
    for (size_t end = std::min(wideList_.size(), wideNext_ + kWideObjects); wideNext_ < end && drawn < most; ++wideNext_) {
        const SunCaster& s = wideList_[wideNext_];
        if (s.cell->doors.shapeDeltas(int(s.placement))) continue;
        wideMap_.place(s.cell->data->scene.placements[s.placement].m);
        for (const Shape& g : s.model->shapes)
            if (g.shadow) wideMap_.draw(g.vao, g.count, g.tex, g.alphaRef), drawn += g.count / 3;
    }
    wideTris_ = wideMap_.pieces > 1 ? wideTris_ + drawn : drawn;
    const bool whole = wideNext_ >= wideList_.size();
    wideMap_.end(whole), wideMade_ += whole;
}

// La luz de una cosa suelta que no está en las celdas (el Vertibird, otro jugador, lo que ha puesto la partida), según le dé el
// sol a ella y no al jugador. key: cuál es. Vale hasta la siguiente llamada
const f3::CellScene& ExteriorView::lighting(uint32_t key, const float (*at)[3], int count) {
    const auto [it, fresh] = spotsLit_.try_emplace(key);
    Lit& l = it->second;
    if (fresh || frames_ - l.asked >= 20) {
        l.goal = 1, l.asked = frames_;
        if (fxgl::relief && sunMap_.ready()) {
            l.goal = 0;
            for (int i = 0; i < count; ++i) l.goal += sunAt(at[i]) / float(count);
        }
        if (fresh || frames_ - l.frame > 60) l.seen = l.goal;
    }
    const float step = 0.06f * float(std::min(frames_ - l.frame, 20u));
    l.seen += std::clamp(l.goal - l.seen, -step, step);
    l.frame = frames_;
    const float seen = l.seen;
    if (spotsLit_.size() > 64) {
        for (auto i = spotsLit_.begin(); i != spotsLit_.end();) i = frames_ - i->second.frame > 600 ? spotsLit_.erase(i) : std::next(i);
    }
    litAt_ = light_;
    for (int k = 0; k < 3; ++k) litAt_.directional[k] = fullSun_[k] * seen, litAt_.directionalG[k] = fullSun_[3 + k] * seen;
    return litAt_;
}

float ExteriorView::sunAt(const float at[3]) const {
    const float* d = sky_.state().sunDir;
    const float from[3] = {at[0] + d[0] * 20, at[1] + d[1] * 20, at[2] + d[2] * 20};
    return raycast(from, d, 6000) < 0 ? 1.0f : 0.0f;
}

void ExteriorView::freeCell(Cell& c) {
    mirror_.abandon(), mirrorList_.clear();
    bankStale_ = true;
    // Lo que le faltaba por pintar de ella en los mapas del sol; lo demás sigue, que volando se sueltan celdas a cada momento
    for (auto [list, next] : {std::pair{&sunList_, sunNext_}, {&wideList_, wideNext_}})
        list->erase(std::remove_if(list->begin() + long(std::min(next, list->size())), list->end(), [&](const SunCaster& s) { return s.cell == &c; }), list->end());
    if (onArea && c.uploaded && c.data && c.data->kind == f3::ExteriorKind::Objects) onArea(c.data->scene, c.data->collision, false);
    if (c.tVao) glDeleteVertexArrays(1, &c.tVao);
    if (c.tVbo) glDeleteBuffers(1, &c.tVbo);
    if (c.tIbo) glDeleteBuffers(1, &c.tIbo);
    c.tVao = c.tVbo = c.tIbo = 0;
    for (Water& w : c.water) {
        glDeleteVertexArrays(1, &w.vao);
        glDeleteBuffers(1, &w.vbo);
        glDeleteBuffers(1, &w.ibo);
    }
    c.water.clear();
    for (Model*& m : c.models) {
        if (!m) continue;
        if (--m->refs <= 0) {
            for (Shape& s : m->shapes) {
                glDeleteVertexArrays(1, &s.vao);
                glDeleteBuffers(1, &s.vbo);
                glDeleteBuffers(1, &s.ibo);
            }
            for (auto it = models_.begin(); it != models_.end(); ++it)
                if (&it->second == m) { models_.erase(it); break; }
        }
        m = nullptr;
    }
    if (c.texPaths.empty() && c.data) c.texPaths = texturePaths(*c.data);  // sin empezar a subir: también las esperaba
    for (size_t i = 0; i < c.texPaths.size(); ++i) releaseTex(c.texPaths[i], i < c.texUp);
    c.texUp = 0;
    c.texPaths.clear();
}

// Quita de lo que se va a pintar lo que no ve ninguno de los dos ojos. Los dos mapas a la vez, uno en otro hilo
void ExteriorView::hideCovered(const float vp[16], const float eye[3]) {
    const double t0 = nowMs();
    const bool two = Stereo::get().on();
    float right[16];
    if (two) Stereo::get().right(vp, right);
    std::vector<Cell*> cells;
    for (auto& [k, c] : cells_) {
        for (bool& q : c.quadGone) q = false;
        if (!c.uploaded || (!walls_ && c.data->cover.models.empty() && c.data->cover.land.empty())) continue;
        c.data->cover.owner = &c;
        c.data->cover.seen.resize(c.data->scene.placements.size(), 0);  // aquí y no en los dos hilos
        cells.push_back(&c);
    }
    if (walls_) walls_->seen.resize(cabin_->placements.size(), 0);
    auto still = [](const Cell& c, int i) { return !c.doors.shapeDeltas(i) && !c.fx.shapes(i); };
    auto look = [&](f3::Occlusion& o, const float m[16]) {
        if (walls_) return o.window(*walls_, *cabin_, m, eye);  // desde la cabina, los edificios no tapan casi nada
        o.start(m, eye, kCoverTriangles, f3::Occlusion::Pick::Cheapest);
        for (Cell* c : cells) o.add(c->data->cover, c->data->scene);
        o.finish([&](const f3::Occluders& s, int i) { return still(*static_cast<const Cell*>(s.owner), i); });
    };
    if (two) coverTask_.run([&] { look(cover_[1], right); });
    look(cover_[0], vp);
    if (two) coverTask_.wait();
    auto gone = [&](const Blended& b) {
        Cell& c = const_cast<Cell&>(*b.cell);
        const f3::CellScene& sc = c.data->scene;
        const bool moves = !still(c, int(b.placement));
        for (int e = 0; e < (two ? 2 : 1); ++e)
            if (!cover_[e].hides(c.data->cover, sc, int(b.placement), moves)) return false;
        return true;
    };
    for (std::vector<Blended>* list : {&near_, &lod_, &blended_, &hairy_})
        list->erase(std::remove_if(list->begin(), list->end(), [&](const Blended& b) {
            const bool out = gone(b);
            if (out && list != &blended_ && list != &hairy_) covered_ += b.model->shapes.size();
            return out;
        }), list->end());
    for (Cell* c : cells) {
        if (!c->terrainUp || !c->tVao) continue;
        if (!c->quadBoxed) {
            for (int q = 0; q < 4; ++q) f3::terrainBox(c->data->terrain, q, c->quadLo[q], c->quadHi[q]);
            c->quadBoxed = true;
        }
        for (int q = 0; q < 4; ++q) {
            c->quadGone[q] = true;
            for (int e = 0; e < (two ? 2 : 1) && c->quadGone[q]; ++e) c->quadGone[q] = cover_[e].hidesBox(c->quadSeen[q], c->quadLo[q], c->quadHi[q]);
        }
    }
    perfCover_.add(nowMs() - t0);
}

void ExteriorView::draw(const float vp[16], const float eye[3], bool cover) {
    if (!active_) return;
    coverOn_ = false;
    struct Measure {
        Perf& p;
        double t;
        size_t &most, &calls, before;
        ~Measure() { p.add(nowMs() - t), most = std::max(most, calls - before); }
    } measure{perfDraw_, nowMs(), mostCalls_, drawCalls_, drawCalls_};
    ++drawPasses_;
    std::memcpy(lastEye_, eye, sizeof(lastEye_));
    lastEyeValid_ = true;
    const EyesFrustum fr = Stereo::get().frustum(vp);
    glEnable(GL_DEPTH_TEST);
    glFrontFace(GL_CCW);
    glCullFace(GL_BACK);
    glEnable(GL_CULL_FACE);
    const f3::SkyState& sky = sky_.state();
    sunMap_.bind(), wideMap_.bind();
    const float dark[3] = {0, 0, 0};
    float sunShade[3];
    f3::skyVertexLight(sky, dark, sunShade);
    // Los focos de las lámparas que se ven (modo Quality), en las celdas con objetos. Lejos no se distinguen
    spots_.clear(), groundSpots_.clear();
    for (const auto& [k, c] : cells_)
        if (c.uploaded && !c.data->scene.spots.empty())
            for (const f3::SpotLight* s : f3::spotsOn(c.data->scene)) {
                const float d[3] = {s->pos[0] - eye[0], s->pos[1] - eye[1], s->pos[2] - eye[2]};
                if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > kSpotFar * kSpotFar || !fr.sphere(s->pos, s->radius)) continue;
                spots_.push_back(s);
                if (s->ground) groundSpots_.push_back(s);
            }
    // Lo que está más allá de kPlain y sin foco que le llegue va con el programa sencillo. far: hasta su punto más cercano
    auto plain = [&](float far, const std::vector<const f3::SpotLight*>& on, const float at[3], float radius) {
        if (far < kPlain || !farTerrain_) return false;
        for (const f3::SpotLight* s : on) {
            const float d[3] = {s->pos[0] - at[0], s->pos[1] - at[1], s->pos[2] - at[2]}, r = s->radius + radius;
            if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] < r * r) return false;
        }
        return true;
    };

    // Orden: de cerca a lejos, para que la GPU descarte lo que ya queda detrás. Lo que tapa entero, el terreno, lo
    // recortado (rejillas, hojas), el LOD y el cielo; encima, lo que se mezcla con lo de detrás.
    auto drawTerrain = [&] {
        // Terreno: el de cerca, y luego el de lejos
        const float half = f3::kExteriorCellSize / 2;
        ground_.clear();
        for (const auto& [k, c] : cells_) {
            if (!c.terrainUp || !c.tVao) continue;
            const float dx = c.data->terrain.originX() + half - eye[0], dy = c.data->terrain.originY() + half - eye[1];
            ground_.push_back({dx * dx + dy * dy, &c});
        }
        std::sort(ground_.begin(), ground_.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (const bool distant : {false, true}) {
        if (distant && !farTerrain_) break;
        const TerrainU& tu_ = distant ? tf_ : this->tu_;
        glUseProgram(distant ? farTerrain_ : terrainProg_);
        glUniformMatrix4fv(tu_.vp, 1, GL_FALSE, vp);
        glUniform3fv(tu_.eye, 1, eye);
        glUniform3fv(tu_.ambient, 1, sky.ambientG);
        glUniform3fv(tu_.sun, 1, sky.sunlightG);
        glUniform3fv(tu_.sunDir, 1, sky.sunDir);
        glUniform3fv(tu_.fogColor, 1, sky.fogColor);
        glUniform3f(tu_.fog, sky.fogNear, sky.fogFar, sky.fogPower);
        glUniform4fv(tu_.grade, 1, sky.grade); glUniform1f(tu_.gradeOff, sky.gradeOff);
        glUniform1i(tu_.base, 0);
        if (!distant) {
            lampT_.set(lamp_);
            spotT_.begin(groundSpots_, eye, kSpotFar);
            sunT_.set(sunMap_.now().m, sunOn_, sunSoft_, sunShade);
        }
        if (farTerrain_) (distant ? sunTF_ : sunT_).setWide(wideMap_.now().m, farShade_ ? wideOn_ : 0, sunShade);
        for (int i = 0; i < f3::kMaxLandLayers; ++i) glUniform1i(tu_.layer[i], 1 + i);
        for (const auto& [far, cell] : ground_) {
            const Cell& c = *cell;
            const f3::TerrainChunk& t = c.data->terrain;
            float hz = (t.maxZ - t.minZ) / 2;
            float center[3] = {t.originX() + half, t.originY() + half, (t.minZ + t.maxZ) / 2};
            if (!fr.sphere(center, std::sqrt(2 * half * half + hz * hz))) continue;
            // Los cuadrantes que tocan en esta vuelta
            const float cornerR = std::sqrt(half * half / 2 + hz * hz);
            bool mine[4], any = false;
            for (int q = 0; q < 4; ++q) {
                const float corner[3] = {center[0] + (q & 1 ? half : -half) / 2, center[1] + (q & 2 ? half : -half) / 2, center[2]};
                const float d[3] = {corner[0] - eye[0], corner[1] - eye[1], corner[2] - eye[2]};
                mine[q] = plain(std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) - cornerR, groundSpots_, corner, cornerR) == distant;
                any = any || mine[q];
            }
            if (!any) continue;
            glUniform2f(tu_.origin, t.originX(), t.originY());
            setLights(tu_.lightCount, tu_.lightPos, tu_.lightColor, tu_.lightRadius, c.data->scene, c.terrainLights,
                      c.terrainLightCount, center, std::sqrt(2 * half * half + hz * hz));
            if (!distant) lampT_.at(center, std::sqrt(2 * half * half + hz * hz));
            glBindVertexArray(c.tVao);
            const int first = (eye[0] > center[0] ? 1 : 0) | (eye[1] > center[1] ? 2 : 0);  // el cuadrante más cercano
            for (int i = 0; i < 4; ++i) {
                const int q = first ^ i;
                if (!mine[q] || (coverOn_ && c.quadGone[q])) continue;
                for (int u = 0; u <= c.quadLayers[q]; ++u) {
                    glActiveTexture(GLenum(GL_TEXTURE0 + u));
                    glBindTexture(GL_TEXTURE_2D, c.quadTex[q][u] ? c.quadTex[q][u] : fallbackTex_);
                }
                glUniform1i(tu_.layers, c.quadLayers[q]);
                const float corner[3] = {center[0] + (q & 1 ? half : -half) / 2, center[1] + (q & 2 ? half : -half) / 2, center[2]};
                if (!distant) spotT_.at(corner, cornerR);
                glDrawElements(GL_TRIANGLES, c.quadCount[q], GL_UNSIGNED_SHORT, (void*)(size_t(c.quadFirst[q]) * 2));
                ++drawCalls_, triangles_ += size_t(c.quadCount[q] / 3), plainTriangles_ += distant ? size_t(c.quadCount[q] / 3) : 0;
            }
        }
        }
        glActiveTexture(GL_TEXTURE0);
    };

    // Objetos: opacos, luego transparentes y agua
    Sent sentCut, sentSolid, sentFar[2];
    bool distant = false;  // con los programas de lejos
    const ObjectU* ou = &ou_;
    Sent* sent = &sentCut;
    fxgl::Uniforms* fx = &fxu_;
    GLuint lastTex = 0, lastGlow = 0, lastRelief = 0, lastVao = 0;
    bool closeUp = false;  // lo que se pinta ahora está a la distancia del relieve
    bool fineUp = false;   // y a la del grano
    int lastCull = -1;
    fxgl::DepthNudge nudge;
    auto forget = [&] { lastTex = lastGlow = lastRelief = lastVao = 0, lastCull = -1, mirrorC_.forget(), mirrorS_.forget(); };  // otro ha tocado el estado de OpenGL
    auto use = [&](bool solid, bool far) {
        distant = far;
        solid = solid && (far || solidProg_ != objectProg_);
        glUseProgram(far ? farProg_[solid] : solid ? solidProg_ : objectProg_);
        ou = far ? &uf_[solid] : solid ? &os_ : &ou_, sent = far ? &sentFar[solid] : solid ? &sentSolid : &sentCut, fx = far ? &fxf_[solid] : solid ? &fxs_ : &fxu_;
        glActiveTexture(GL_TEXTURE0);
        forget();
    };
    auto start = [&](bool solid, bool far) {  // lo que vale para todo el ojo
        use(solid, far);
        glUniformMatrix4fv(ou->vp, 1, GL_FALSE, vp);
        glUniform3fv(ou->eye, 1, eye);
        glUniform3fv(ou->ambient, 1, sky.ambientG);
        glUniform3fv(ou->sun, 1, sky.sunlightG);
        glUniform3fv(ou->sunDir, 1, sky.sunDir);
        glUniform3fv(ou->fogColor, 1, sky.fogColor);
        glUniform3f(ou->fog, sky.fogNear, sky.fogFar, sky.fogPower);
        glUniform4fv(ou->grade, 1, sky.grade); glUniform1f(ou->gradeOff, sky.gradeOff);
        glUniform1i(ou->tex, 0);
        glUniform1i(ou->glow, 1);
        glUniform4f(ou->tint, 1, 1, 1, 1);
        if (!far) {
            glUniform1i(ou->relief, fxgl::kReliefUnit);
            (ou == &os_ ? mirrorS_ : mirrorC_).begin();
            (ou == &os_ ? lampS_ : lampC_).set(lamp_);
            (ou == &os_ ? spotS_ : spotC_).begin(spots_, eye, kSpotFar);
            (ou == &os_ ? sunS_ : sunC_).set(sunMap_.now().m, sunOn_, sunSoft_, sunShade);
        }
        if (farTerrain_) (far ? sunF_[solid] : ou == &os_ ? sunS_ : sunC_).setWide(wideMap_.now().m, farShade_ ? wideOn_ : 0, sunShade);
        glUniform1iv(ou->holeBits, kHoleSide, holeBits_);
        glUniform1f(ou->show, 1);
        glUniform2f(ou->holeCell0, float(centerX_ - kTerrainRadius) * f3::kExteriorCellSize,
                    float(centerY_ - kTerrainRadius) * f3::kExteriorCellSize);
    };
    auto put = [](GLint at, int& last, int v) {
        if (last != v) glUniform1i(at, last = v);
    };
    auto putf = [](GLint at, float& last, float v) {
        if (last != v) glUniform1f(at, last = v);  // NAN: siempre distinto
    };
    const float noHole[4] = {1, 1, 0, 0};
    auto setHole = [&](f3::ExteriorKind kind) {
        if (sent->hole == int(kind)) return;
        sent->hole = int(kind);
        glUniform4fv(ou->hole, 1, kind == f3::ExteriorKind::LodTerrain ? holeTerrain_ : noHole);
        glUniform1i(ou->holeOn, kind == f3::ExteriorKind::LodObjects);
    };
    // deltas: puerta animada (una transformación por forma, encima de la de la colocación)
    // pals: paletas de huesos de la colocación (personajes), por forma
    // SpaceWarp: lo que se mueve por su cuenta, apuntado al pintarlo (lo transparente y el LOD no cuentan)
    SpaceWarp& warp = SpaceWarp::get();
    struct { const f3::CellScene* scene = nullptr; size_t placement = 0; const float* was = nullptr; } track;
    enum Pass { kSolid, kCut, kLod, kCore, kEdge, kBlend };  // como drawScene (main.cpp): el pelo, núcleo y bordes
    bool holes = false;  // lo que se pinta ahora se está deshaciendo: hasta lo que tapa entero va con lo recortado
    const auto melting = [](const Blended& b) {
        f3::MagicLook look;
        return b.cell->data->kind == f3::ExteriorKind::Objects && fxgl::Magic::get().look(b.cell->data->scene.placements[b.placement].refId, look) && look.hole < 1;
    };
    auto drawShapes = [&](const Model& m, Pass pass, const float* placeM = nullptr,
                          const std::vector<f3::NifXform>* deltas = nullptr,
                          const std::vector<std::vector<float>>* pals = nullptr,
                          const std::vector<f3::FxShapeState>* states = nullptr) {
        bool displaced = false;
        const float still[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        float pm[16];
        // Varios vidrios en un modelo: los demás en su orden, y ellos de lejos a cerca
        const bool sorts = pass == kBlend && m.alone > 1 && m.shapes.size() <= 64;
        std::pair<float, size_t> turns[64];
        if (sorts) {
            for (size_t i = 0; i < m.shapes.size(); ++i)
                turns[i] = {m.shapes[i].alone ? -f3::glassFar2(m.shapes[i].center, placeM ? placeM : still, eye) : -1e30f, i};
            std::sort(turns, turns + m.shapes.size());
        }
        for (size_t turn = 0; turn < m.shapes.size(); ++turn) {
            const Shape& g = m.shapes[sorts ? turns[turn].second : turn];
            const bool hairPass = pass == kCore || pass == kEdge;
            if (g.hair ? !hairPass : g.blend ? pass != kBlend : pass != kLod && pass != (g.solid() && !holes ? kSolid : kCut)) continue;
            const f3::FxShapeState* st = states && g.shape >= 0 && size_t(g.shape) < states->size() ? &(*states)[size_t(g.shape)] : nullptr;
            if (st && st->hidden) continue;
            fx->set(g.fx, st);
            if (g.skinned) {
                const std::vector<float>* rows =
                    pals && g.shape >= 0 && size_t(g.shape) < pals->size() ? &(*pals)[size_t(g.shape)] : nullptr;
                if (!rows || rows->empty()) continue;  // aún sin pose: no se pinta en espacio de la malla
                put(ou->skinned, sent->skinned, 1);
                BoneBuffer::get().set(*rows);
            } else {
                put(ou->skinned, sent->skinned, 0);
            }
            const f3::NifXform* delta = deltas && placeM && g.shape >= 0 && size_t(g.shape) < deltas->size() ? &(*deltas)[size_t(g.shape)]
                                        : st && st->moved && placeM ? &st->delta : nullptr;
            const bool noted = track.scene && placeM && (g.skinned || delta || track.was);
            auto note = [&](const float* model, const float* was) {
                warp.addWorld(warpKey(track.scene, track.placement, g.shape), g.vao, g.count, model, g.skinned ? &(*pals)[size_t(g.shape)] : nullptr,
                              g.doubleSided, was, g.tex, pass == kCore ? std::max(g.alphaRef, f3::kHairCore) : g.alphaRef);
            };
            if (noted && !delta) note(placeM, track.was);
            if (delta) {
                const f3::NifXform& x = *delta;
                float dm[16] = {0};
                for (int r = 0; r < 3; ++r)
                    for (int c = 0; c < 3; ++c) dm[c * 4 + r] = x.s * x.r[r * 3 + c];
                for (int r = 0; r < 3; ++r) dm[12 + r] = x.t[r];
                dm[15] = 1;
                for (int c = 0; c < 4; ++c)
                    for (int r = 0; r < 4; ++r) {
                        float v = 0;
                        for (int k = 0; k < 4; ++k) v += placeM[k * 4 + r] * dm[c * 4 + k];
                        pm[c * 4 + r] = v;
                    }
                glUniformMatrix4fv(ou->model, 1, GL_FALSE, pm);
                if (noted) note(pm, nullptr);
                displaced = true;
            } else if (displaced) {  // la pieza anterior se movía; esta va en su sitio
                glUniformMatrix4fv(ou->model, 1, GL_FALSE, placeM);
                displaced = false;
            }
            put(ou->hasTex, sent->hasTex, g.tex ? 1 : 0);
            put(ou->unlit, sent->unlit, g.unlit ? 1 : 0);
            putf(ou->alphaRef, sent->alphaRef, pass == kCore ? std::max(g.alphaRef, f3::kHairCore) : hairPass ? std::max(g.alphaRef, 0.004f) : g.alphaRef);
            putf(ou->matAlpha, sent->matAlpha, st ? st->alpha : g.matAlpha);
            const float* light = st && st->colored ? st->color : g.emissive;
            if (sent->emissive[0] != light[0] || sent->emissive[1] != light[1] || sent->emissive[2] != light[2]) {
                std::memcpy(sent->emissive, light, sizeof(sent->emissive));
                glUniform3fv(ou->emissive, 1, light);
            }
            put(ou->hasGlow, sent->hasGlow, g.glow ? 1 : 0);
            if (g.glow && g.glow != lastGlow) {
                glActiveTexture(GL_TEXTURE1);
                glBindTexture(GL_TEXTURE_2D, lastGlow = g.glow);
                glActiveTexture(GL_TEXTURE0);
            }
            if (fxgl::relief && !distant) {
                const bool bumps = closeUp && g.relief;
                put(ou->hasRelief, sent->hasRelief, bumps ? 1 : 0);
                if (bumps) putf(ou->gloss, sent->gloss, g.gloss), (ou == &os_ ? mirrorS_ : mirrorC_).set(g.mirror, fineUp && !g.glow && !g.skinned && !g.blend && !g.hair);
                if (bumps && g.relief != lastRelief) {
                    glActiveTexture(GL_TEXTURE0 + fxgl::kReliefUnit);
                    glBindTexture(GL_TEXTURE_2D, lastRelief = g.relief);
                    glActiveTexture(GL_TEXTURE0);
                }
            }
            put(ou->additive, sent->additive, fxgl::blendKind(g.blend, g.dst));
            const bool open = g.doubleSided && !g.glass;
            if (lastCull != int(!open)) {
                lastCull = !open;
                if (open) glDisable(GL_CULL_FACE);
                else glEnable(GL_CULL_FACE);
            }
            nudge.decal(g.decal);
            if (pass > kLod) glBlendFunc(g.src, g.dst);
            if (g.tex && g.tex != lastTex) glBindTexture(GL_TEXTURE_2D, lastTex = g.tex);  // sin textura no se lee
            if (g.vao != lastVao) glBindVertexArray(lastVao = g.vao);
            drawCalls_ += fxgl::drawGlass(g.count, g.glass, g.parts, displaced ? pm : placeM ? placeM : still, eye);
            triangles_ += size_t(g.count / 3), plainTriangles_ += distant ? size_t(g.count / 3) : 0;
        }
    };
    // Lo que se ve: lo opaco se pinta de cerca a lejos; lo transparente, después y al revés, para que lo de detrás no
    // tape lo de delante
    blended_.clear(), hairy_.clear(), near_.clear(), lod_.clear();
    for (const auto& [k, c] : cells_) {
        if (!c.uploaded || c.data->kind == f3::ExteriorKind::Terrain) continue;
        const f3::CellScene& sc = c.data->scene;
        const float old = age(c);
        const bool things = c.data->kind == f3::ExteriorKind::Objects;
        for (size_t pi = 0; pi < sc.placements.size(); ++pi) {
            const f3::Placement& p = sc.placements[pi];
            if (p.hidden || int(pi) == c.data->terrainPlacement) continue;
            const Model* m = size_t(p.model) < c.models.size() ? c.models[size_t(p.model)] : nullptr;
            if (!m) continue;
            float dx = p.center[0] - eye[0], dy = p.center[1] - eye[1], dz = p.center[2] - eye[2];
            float d2 = dx * dx + dy * dy + dz * dz;
            if (p.radius < kSmallObjectRadius && d2 > kSmallObjectDistance * kSmallObjectDistance) continue;
            // El suelo lejano que llega sustituye a otro: ese no se funde
            float show = 1;
            if (walls_ && p.radius > 0 && c.data->kind != f3::ExteriorKind::LodTerrain) {
                const float away = std::sqrt(d2);
                show = things && !(p.actor && away < kSmallObjectDistance) ? f3::FlightView::shows(p.radius, away, old, farTiny_) : std::min(1.0f, old / f3::FlightView::kFade);
                if (p.radius < kSmallObjectRadius) show = std::min(show, (kSmallObjectDistance - away) / 1000);  // lo menudo, hasta donde se corta
                // Lo que también traen los edificios lejanos, solo cerca
                if (things && pi < c.data->alsoFar.size() && c.data->alsoFar[pi]) show = c.close ? std::min(show, since(c.closeAt) / f3::FlightView::kFade) : 0;
                if (show <= 0) continue;
            }
            if (p.radius > 0 && !fr.sphere(p.center, p.radius)) continue;
            if (m->hasBlend) blended_.push_back({d2, &c, pi, m, show});
            if (m->hasHair) hairy_.push_back({d2, &c, pi, m, show});
            if (m->hasSolid || m->hasCut)
                (things ? near_ : lod_).push_back({std::max(0.0f, std::sqrt(d2) - p.radius), &c, pi, m, show});
        }
    }
    if (cover && fxgl::relief) {
        size_t calls = 0;
        for (const Blended& b : near_) calls += b.model->shapes.size();
        if (walls_ || calls >= kCoverFrom) hideCovered(vp, eye), coverOn_ = true;
    }
    nearCalls_ = 0;
    for (const Blended& b : near_) nearCalls_ += b.model->shapes.size();
    auto closer = [](const Blended& a, const Blended& b) { return a.dist2 < b.dist2; };
    std::sort(near_.begin(), near_.end(), closer);
    std::sort(lod_.begin(), lod_.end(), closer);
    std::sort(blended_.begin(), blended_.end(), [](const Blended& a, const Blended& b) { return a.dist2 > b.dist2; });
    auto drawOne = [&](const Blended& b, Pass pass) {
        const f3::ExteriorKind kind = b.cell->data->kind;
        setHole(kind);
        const f3::Placement& bp = b.cell->data->scene.placements[b.placement];
        const float* pm = bp.m;
        const float ex = bp.center[0] - eye[0], ey = bp.center[1] - eye[1], ez = bp.center[2] - eye[2], reach = f3::kReliefFar + bp.radius;
        closeUp = kind == f3::ExteriorKind::Objects && ex * ex + ey * ey + ez * ez < reach * reach;
        const float fine = f3::kDetailFar + bp.radius;
        fineUp = closeUp && !bp.actor && ex * ex + ey * ey + ez * ez < fine * fine;
        glUniformMatrix4fv(ou->model, 1, GL_FALSE, pm);
        const bool dark = bp.lightCount <= 0 && !flashReaches(bp.center, bp.radius);
        if (!dark || sent->lights != 0)
            setLights(ou->lightCount, ou->lightPos, ou->lightColor, ou->lightRadius, b.cell->data->scene, bp.lights, bp.lightCount,
                      bp.center, bp.radius);
        sent->lights = dark ? 0 : -2;
        if (!distant) {
            (ou == &os_ ? lampS_ : lampC_).at(bp.center, bp.radius);
            fxgl::SpotUniforms& lamps = ou == &os_ ? spotS_ : spotC_;
            if (kind == f3::ExteriorKind::Objects && !spots_.empty()) lamps.at(bp.center, bp.radius);
            else lamps.none();
        }
        holes = b.show < 1 || (!distant && melting(b));
        if (holes && pass == kSolid) return;
        putf(ou->show, sent->show, b.show);
        if (!distant) {
            (ou == &os_ ? magicS_ : magicC_).set(kind == f3::ExteriorKind::Objects ? bp.refId : 0);
        }
        track.scene = nullptr;
        // Los objetos quietos de lejos ni se miran: si algo se mueve allí, no se nota
        if (warp.recording() && kind == f3::ExteriorKind::Objects && (pass == kSolid || pass == kCut || pass == kCore) &&
            (bp.actor || b.dist2 < kWarpNear)) {
            track.scene = &b.cell->data->scene, track.placement = b.placement;
            track.was = warp.moved(warpKey(track.scene, b.placement, -1), pm);
        }
        drawShapes(*b.model, pass, pm, b.cell->doors.shapeDeltas(int(b.placement)),
                   b.placement < b.cell->palettes.size() ? &b.cell->palettes[b.placement] : nullptr,
                   b.cell->fx.shapes(int(b.placement)));
    };
    // Los que van con el programa sencillo, al final, y en su mismo orden
    const auto plainFrom = std::stable_partition(near_.begin(), near_.end(), [&](const Blended& b) {
        const f3::Placement& p = b.cell->data->scene.placements[b.placement];
        f3::MagicLook look;
        return !plain(b.dist2, spots_, p.center, p.radius) || fxgl::Magic::get().look(p.refId, look);
    });
    start(true, false);
    for (auto b = near_.begin(); b != plainFrom; ++b)
        if (b->model->hasSolid) drawOne(*b, kSolid);
    if (plainFrom != near_.end()) start(true, true);
    for (auto b = plainFrom; b != near_.end(); ++b)
        if (b->model->hasSolid) drawOne(*b, kSolid);
    nudge.decal(false);
    drawTerrain();
    start(false, false);
    for (auto b = near_.begin(); b != plainFrom; ++b)
        if (b->model->hasCut || b->show < 1 || melting(*b)) drawOne(*b, kCut);
    if (farTerrain_) start(false, true);
    for (auto b = plainFrom; b != near_.end(); ++b)
        if (b->model->hasCut || b->show < 1) drawOne(*b, kCut);
    for (const Blended& b : lod_) drawOne(b, kLod);
    nudge.decal(false);
    drawSky(vp, eye);
    drawWhale(vp, eye);
    use(false, false);
    glEnable(GL_BLEND);
    for (const Blended& b : hairy_) drawOne(b, kCore);
    glDepthMask(GL_FALSE);
    glUniform1f(ou->alphaTop, f3::kHairCore);
    for (const Blended& b : hairy_) drawOne(b, kEdge);
    glUniform1f(ou->alphaTop, 0);
    nudge.decal(false);
    drawWater(vp, eye, fr);  // antes que los demás transparentes, que casi siempre están por encima del agua
    forget();
    for (const Blended& b : blended_) drawOne(b, kBlend);
    fxu_.reset(), magicC_.none();
    putf(ou->show, sent->show, 1);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glEnable(GL_CULL_FACE);
    nudge.decal(false);
    if (ptrPlacement_ >= 0 && ptrShown_) drawPointed();
    glBindVertexArray(0);
}

// ---------------------------------------------------------------- puntero de depuración

bool ExteriorView::point(const float origin[3], const float dir[3], float dist, f3::RayPick& pick) {
    ptrPlacement_ = -1;
    pick = {};
    pick.dist = dist;
    for (const auto& [k, c] : cells_) {
        if (!c.uploaded || c.data->kind != f3::ExteriorKind::Objects) continue;
        const bool nearer = f3::pickScene(c.data->scene, origin, dir, [&cell = c](int pi) {
            f3::PickPose p;
            if (size_t(pi) < cell.palettes.size()) p.bones = &cell.palettes[size_t(pi)];
            p.pieces = cell.doors.shapeDeltas(pi);
            p.fx = cell.fx.shapes(pi);
            return p;
        }, pick);
        if (nearer) ptrCell_ = k, ptrPlacement_ = pick.placement;
    }
    return ptrPlacement_ >= 0;
}

const f3::CellScene* ExteriorView::pointed(bool& terrain) const {
    const auto it = cells_.find(ptrCell_);
    if (ptrPlacement_ < 0 || it == cells_.end() || size_t(ptrPlacement_) >= it->second.data->scene.placements.size()) return nullptr;
    terrain = ptrPlacement_ == it->second.data->terrainPlacement;
    return &it->second.data->scene;
}

void ExteriorView::skipHours(float hours) {
    sky_.setShift(sky_.shift() + hours);
    const f3::WeatherDef* w = sky_.weather(sky_.state().weather);
    XLOGI("cielo: ahora son las %.1f, tiempo %s", double(sky_.hour()), w ? w->editorId.c_str() : "-");
}

// Lo señalado se vuelve a pintar encima, sumando rojo
void ExteriorView::drawPointed() {
    const auto it = cells_.find(ptrCell_);
    if (it == cells_.end() || size_t(ptrPlacement_) >= it->second.data->scene.placements.size() || ptrPlacement_ == it->second.data->terrainPlacement) return;
    const Cell& c = it->second;
    const f3::Placement& p = c.data->scene.placements[size_t(ptrPlacement_)];
    const Model* m = size_t(p.model) < c.models.size() ? c.models[size_t(p.model)] : nullptr;
    if (!m) return;
    glUseProgram(objectProg_);
    const float noHole[4] = {1, 1, 0, 0};
    glUniform4fv(ou_.hole, 1, noHole);
    glUniform1i(ou_.holeOn, 0);
    glUniform1f(ou_.show, 1);
    glUniform1i(ou_.hasTex, 0);
    glUniform1i(ou_.unlit, 1);
    glUniform1f(ou_.alphaRef, -1);
    glUniform1f(ou_.matAlpha, 1);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    glDepthMask(GL_FALSE);
    glDepthFunc(GL_LEQUAL);
    glDisable(GL_CULL_FACE);
    glUniformMatrix4fv(ou_.model, 1, GL_FALSE, p.m);
    glUniform4f(ou_.tint, 0.5f, 0.08f, 0.0f, 1);
    glUniform1i(ou_.additive, 1);
    const auto* bones = size_t(ptrPlacement_) < c.palettes.size() ? &c.palettes[size_t(ptrPlacement_)] : nullptr;
    for (const Shape& g : m->shapes) {
        const std::vector<float>* rows = g.skinned && bones && g.shape >= 0 && size_t(g.shape) < bones->size() ? &(*bones)[size_t(g.shape)] : nullptr;
        if (g.skinned && (!rows || rows->empty())) continue;
        glUniform1i(ou_.skinned, rows ? 1 : 0);
        if (rows) BoneBuffer::get().set(*rows);
        glBindVertexArray(g.vao);
        glDrawElements(GL_TRIANGLES, g.count, GL_UNSIGNED_SHORT, nullptr);
    }
    glUniform1i(ou_.skinned, 0);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    glUniform1i(ou_.additive, 0);
    glDisable(GL_BLEND);
    glUniform4f(ou_.tint, 1, 1, 1, 1);
    glUniform1i(ou_.unlit, 0);
    glEnable(GL_CULL_FACE);
}

const ExteriorView::Cell* ExteriorView::objectsCellAt(float x, float y) const {
    auto it = cells_.find(f3::ExteriorStreamer::jobKey(f3::ExteriorKind::Objects, 0, f3::cellCoord(x), f3::cellCoord(y)));
    return it == cells_.end() || !it->second.data ? nullptr : &it->second;
}

bool ExteriorView::ready(const float player[3]) const {
    const Cell* c = objectsCellAt(player[0], player[1]);
    return c && c->uploaded;
}

bool ExteriorView::sceneryReady(const float player[3]) const {
    const int cx = f3::cellCoord(player[0]), cy = f3::cellCoord(player[1]);
    if (!ready(player) || !streamer_ || cx != centerX_ || cy != centerY_ || streamer_->pendingScenery()) return false;
    for (const auto& [k, c] : cells_)
        if (!c.uploaded && c.data && (c.data->kind != f3::ExteriorKind::Objects || std::max(std::abs(c.data->x - cx), std::abs(c.data->y - cy)) <= 1)) return false;
    return true;
}

void ExteriorView::hurry(bool on) {
    if (on && !hurry_ && streamer_) streamer_->sceneryFirst();
    hurry_ = on;
}

bool ExteriorView::terrainHeight(float x, float y, float& h) const {
    int cx = f3::cellCoord(x), cy = f3::cellCoord(y);
    for (f3::ExteriorKind k : {f3::ExteriorKind::Objects, f3::ExteriorKind::Terrain}) {
        auto it = cells_.find(f3::ExteriorStreamer::jobKey(k, 0, cx, cy));
        if (it != cells_.end() && it->second.data->hasLand) {
            h = it->second.data->terrain.heightAt(x, y);
            return true;
        }
    }
    return false;
}

bool ExteriorView::objectGround(float x, float y, float zTop, float zBottom, float& z, bool seats) const {
    // Suelo de objetos en (x, y): la celda del punto y sus 8 vecinas (los objetos grandes cruzan el borde)
    int cx = f3::cellCoord(x), cy = f3::cellCoord(y);
    bool found = false;
    float best = zBottom, h;
    for (int oy = -1; oy <= 1; ++oy)
        for (int ox = -1; ox <= 1; ++ox) {
            auto it = cells_.find(f3::ExteriorStreamer::jobKey(f3::ExteriorKind::Objects, 0, cx + ox, cy + oy));
            if (it == cells_.end() || !it->second.uploaded) continue;
            if (it->second.data->collision.groundHeight(x, y, zTop, best, h, seats) && h >= best) {
                best = h;
                found = true;
            }
        }
    if (found) z = best;
    return found;
}

float ExteriorView::raycast(const float from[3], const float dir[3], float maxDist) const {
    float best = -1;
    const int cx = f3::cellCoord(from[0]), cy = f3::cellCoord(from[1]);
    for (int oy = -1; oy <= 1; ++oy)
        for (int ox = -1; ox <= 1; ++ox) {
            auto it = cells_.find(f3::ExteriorStreamer::jobKey(f3::ExteriorKind::Objects, 0, cx + ox, cy + oy));
            f3::CollisionWorld::RayHit hit;
            if (it == cells_.end() || !it->second.uploaded || !it->second.data->collision.raycast(from, dir, best < 0 ? maxDist : best, hit)) continue;
            best = hit.t;
        }
    return best;
}

void ExteriorView::trianglesIn(const float lo[3], const float hi[3], std::vector<f3::CollisionTri>& out) const {
    for (int cy = f3::cellCoord(lo[1]); cy <= f3::cellCoord(hi[1]); ++cy)
        for (int cx = f3::cellCoord(lo[0]); cx <= f3::cellCoord(hi[0]); ++cx)
            for (f3::ExteriorKind k : {f3::ExteriorKind::Objects, f3::ExteriorKind::Terrain}) {
                auto it = cells_.find(f3::ExteriorStreamer::jobKey(k, 0, cx, cy));
                if (it == cells_.end()) continue;
                if (k == f3::ExteriorKind::Objects && it->second.uploaded) it->second.data->collision.trianglesIn(lo, hi, out);
                if (!it->second.data->hasLand) continue;
                const f3::TerrainChunk& t = it->second.data->terrain;
                const float step = f3::kExteriorCellSize / float(f3::kLandSide - 1);
                auto put = [&](float* v, int x, int y) {
                    v[0] = t.originX() + float(x) * step, v[1] = t.originY() + float(y) * step, v[2] = t.heights[y * f3::kLandSide + x];
                };
                for (int y = 0; y + 1 < f3::kLandSide; ++y)
                    for (int x = 0; x + 1 < f3::kLandSide; ++x) {
                        f3::CollisionTri a, b;
                        const int* k = f3::landCorners(y, x);  // esquina: bit 0, la columna; bit 1, la fila
                        put(a.a, x + (k[0] & 1), y + (k[0] >> 1)), put(a.b, x + (k[1] & 1), y + (k[1] >> 1)), put(a.c, x + (k[2] & 1), y + (k[2] >> 1));
                        put(b.a, x + (k[3] & 1), y + (k[3] >> 1)), put(b.b, x + (k[4] & 1), y + (k[4] >> 1)), put(b.c, x + (k[5] & 1), y + (k[5] >> 1));
                        for (const f3::CollisionTri& c : {a, b})
                            if (std::max({c.a[0], c.b[0], c.c[0]}) >= lo[0] && std::min({c.a[0], c.b[0], c.c[0]}) <= hi[0] &&
                                std::max({c.a[1], c.b[1], c.c[1]}) >= lo[1] && std::min({c.a[1], c.b[1], c.c[1]}) <= hi[1])
                                out.push_back(c);
                    }
                break;  // el terreno es el mismo en las dos
            }
}

bool ExteriorView::groundHeight(float x, float y, float zTop, float zBottom, float& z, bool seats) const {
    // El más alto entre los objetos (colisión de la celda) y el terreno (campo de alturas)
    bool found = false;
    float best = zBottom, h;
    if (objectGround(x, y, zTop, zBottom, h, seats)) { best = h; found = true; }
    if (terrainHeight(x, y, h) && h <= zTop && h >= best) { best = h; found = true; }
    if (found) z = best;
    return found;
}

bool ExteriorView::waterAt(float x, float y, float zTop, float& z, uint32_t* type, bool deep) const {
    int cx = f3::cellCoord(x), cy = f3::cellCoord(y);
    bool found = false;
    float best = -1e30f, h;
    for (int oy = -1; oy <= 1; ++oy)
        for (int ox = -1; ox <= 1; ++ox) {
            auto it = cells_.find(f3::ExteriorStreamer::jobKey(f3::ExteriorKind::Objects, 0, cx + ox, cy + oy));
            if (it == cells_.end() || !it->second.uploaded) continue;
            const f3::CollisionWorld& cw = it->second.data->collision;
            if (cw.waterAt(x, y, zTop, h, deep) && h > best) {
                best = h;
                found = true;
                if (type) *type = cw.waterType();
            }
        }
    if (found) z = best;
    return found;
}

f3::Surface ExteriorView::groundSurface(float x, float y, float z) const {
    // Un objeto bajo los pies (a la altura del suelo): su material
    int cx = f3::cellCoord(x), cy = f3::cellCoord(y);
    for (int oy = -1; oy <= 1; ++oy)
        for (int ox = -1; ox <= 1; ++ox) {
            auto it = cells_.find(f3::ExteriorStreamer::jobKey(f3::ExteriorKind::Objects, 0, cx + ox, cy + oy));
            if (it == cells_.end() || !it->second.uploaded) continue;
            f3::Surface s;
            float h;
            const f3::CollisionWorld& cw = it->second.data->collision;
            if (cw.groundHeight(x, y, z + 8, z - 16, h) && cw.groundSurface(x, y, z + 8, z - 16, s)) return s;
        }
    // El terreno: la textura que más se ve en el vértice más cercano (la base o la capa más opaca)
    auto it = cells_.find(f3::ExteriorStreamer::jobKey(f3::ExteriorKind::Objects, 0, cx, cy));
    if (it == cells_.end() || !it->second.data || !it->second.data->hasLand) return f3::Surface::Dirt;
    const f3::TerrainChunk& t = it->second.data->terrain;
    const float step = f3::kExteriorCellSize / float(f3::kLandSide - 1);
    int vx = std::clamp(int(std::lround((x - t.originX()) / step)), 0, f3::kLandSide - 1);
    int vy = std::clamp(int(std::lround((y - t.originY()) / step)), 0, f3::kLandSide - 1);
    int qx = vx >= f3::kQuadSide - 1 ? 1 : 0, qy = vy >= f3::kQuadSide - 1 ? 1 : 0;
    const f3::TerrainQuadrant& q = t.quad[qy * 2 + qx];
    int lx = vx - qx * (f3::kQuadSide - 1), ly = vy - qy * (f3::kQuadSide - 1);
    int tex = q.baseTexture, best = 96;  // una capa tiene que verse bastante para mandar
    for (int l = 0; l < q.layerCount; ++l) {
        size_t i = size_t(ly * f3::kQuadSide + lx);
        if (i < q.alpha[l].size() && q.alpha[l][i] > best) best = q.alpha[l][i], tex = q.layerTexture[l];
    }
    if (tex < 0 || size_t(tex) >= t.textures.size()) return f3::Surface::Dirt;
    f3::Surface s = f3::surfaceFromTexture(t.textures[size_t(tex)]);
    return s == f3::Surface::ConcSolid && t.textures[size_t(tex)].find("road") == std::string::npos ? f3::Surface::Dirt : s;
}

bool ExteriorView::move(float pos[3], float dx, float dy, float& velZ, float dt) const {
    const Cell* c = objectsCellAt(pos[0] + dx, pos[1] + dy);
    if (!c) c = objectsCellAt(pos[0], pos[1]);
    if (!c) return false;  // aún no ha llegado: el jugador espera quieto
    // La celda y sus 8 vecinas: un objeto es de la celda donde está su origen, pero puede asomar a la de al lado (una curva de
    // carretera larga)
    walk_.near.clear();
    const int cx = f3::cellCoord(pos[0] + dx), cy = f3::cellCoord(pos[1] + dy);
    for (int oy = -1; oy <= 1; ++oy)
        for (int ox = -1; ox <= 1; ++ox) {
            auto it = cells_.find(f3::ExteriorStreamer::jobKey(f3::ExteriorKind::Objects, 0, cx + ox, cy + oy));
            if (it != cells_.end() && it->second.data) walk_.near.push_back({&it->second.data->collision, it->second.uploaded});
        }
    walk_.own = &c->data->collision;
    if (!walk_.terrain) walk_.terrain = [this](float x, float y, float& h) { return terrainHeight(x, y, h); };
    return walk_.move(pos, dx, dy, velZ, dt);
}

ExteriorView::DoorRef ExteriorView::aimedDoor(const float player[3], float yaw) const {
    // Igual que en los interiores: la más centrada en la mirada (±35°) a menos de ~2,3 m
    DoorRef best;
    float bestCos = std::cos(0.6f);
    for (const auto& [k, c] : cells_) {
        if (c.data->kind != f3::ExteriorKind::Objects) continue;
        if (const int i = f3::aimedExteriorDoor(c.data->scene, player, yaw, bestCos); i >= 0) best.cell = k, best.index = i;
    }
    return best;
}

const f3::Door* ExteriorView::door(const DoorRef& d) const {
    auto it = cells_.find(d.cell);
    if (!d.valid() || it == cells_.end() || size_t(d.index) >= it->second.data->scene.doors.size()) return nullptr;
    return &it->second.data->scene.doors[size_t(d.index)];
}

std::vector<std::pair<int, int>> ExteriorView::takeShown() {
    std::vector<std::pair<int, int>> out;
    out.swap(shown_);
    return out;
}

ExteriorView::Cell* ExteriorView::cellOfRef(uint32_t ref, int& placement) {
    placement = -1;
    if (!ref) return nullptr;
    for (auto& [k, c] : cells_) {
        if (!c.data || !c.uploaded || c.data->kind != f3::ExteriorKind::Objects) continue;
        const auto& pl = c.data->scene.placements;
        for (size_t i = 0; i < pl.size(); ++i)
            if (pl[i].refId == ref) {
                placement = int(i);
                return &c;
            }
    }
    return nullptr;
}

bool ExteriorView::moveRef(uint32_t ref, const float pos[3], const float rot[3]) {
    int pi;
    Cell* c = cellOfRef(ref, pi);
    if (!c) return false;
    f3::Placement& p = c->data->scene.placements[size_t(pi)];
    float to[3] = {pos[0], pos[1], pos[2]};
    if (p.actor && !p.anchored)
        to[2] = f3::actorFloor(pos, inFurniture && inFurniture(ref), 60, 400,
                               [this](float x, float y, float top, float bottom, float& z) { return groundHeight(x, y, top, bottom, z, false); });
    if (p.actor && !p.anchored && waterLine) to[2] = waterLine(ref, to);
    f3::movePlacement(p, to, rot);
    for (int i = 1; i <= p.looks; ++i) f3::movePlacement((&p)[i], to, rot);
    if (p.actor) c->data->collision.setActors(c->data->scene);
    return true;
}

bool ExteriorView::setSolid(uint32_t ref, bool on) {
    int pi;
    Cell* c = cellOfRef(ref, pi);
    if (!c) return false;
    c->data->collision.setEnabled(pi, on);
    return true;
}

void ExteriorView::looseNear(const float pos[3], float reach, std::vector<uint32_t>& out) const {
    std::vector<int> at;
    for (int oy = -1; oy <= 1; ++oy)  // las mismas que move
        for (int ox = -1; ox <= 1; ++ox) {
            const auto it = cells_.find(f3::ExteriorStreamer::jobKey(f3::ExteriorKind::Objects, 0, f3::cellCoord(pos[0]) + ox, f3::cellCoord(pos[1]) + oy));
            if (it == cells_.end() || !it->second.data || !it->second.uploaded) continue;
            it->second.data->collision.looseNear(pos, reach, at);
            for (int i : at) out.push_back(it->second.data->scene.placements[size_t(i)].refId);
        }
}

bool ExteriorView::settle(uint32_t ref, const float player[3], float room) {
    int pi;
    Cell* c = cellOfRef(ref, pi);
    return !c || c->data->collision.settle(c->data->scene, pi, player, room);
}

bool ExteriorView::place(uint32_t ref, const f3::NifModel*& model, const float*& m) {
    int pi;
    Cell* c = cellOfRef(ref, pi);
    if (!c) return false;
    const f3::Placement& p = c->data->scene.placements[size_t(pi)];
    if (p.hidden || p.actor) return false;
    model = &c->data->scene.models[size_t(p.model)];
    m = p.m;
    return true;
}

bool ExteriorView::enableRef(uint32_t ref, bool on) {
    int pi;
    Cell* c = cellOfRef(ref, pi);
    if (!c) return false;
    f3::showObject(c->data->scene, c->data->collision, pi, on);
    return true;
}

const f3::CellScene* ExteriorView::sceneOf(uint32_t ref) {
    int pi;
    Cell* c = cellOfRef(ref, pi);
    return c ? &c->data->scene : nullptr;
}

bool ExteriorView::swapActor(uint32_t ref, f3::ActorModel& a) {
    int pi;
    Cell* c = cellOfRef(ref, pi);
    if (!c || !c->data->scene.placements[size_t(pi)].actor) return false;
    f3::CellScene& sc = c->data->scene;
    const size_t had = sc.textures.size();
    const int mi = f3::addActorModel(sc, a);
    for (size_t i = had; i < sc.textures.size(); ++i) {
        const auto im = a.images.find(sc.textures[i]);
        acquireTex(*c->data, sc.textures[i], im == a.images.end() ? nullptr : &im->second);
        c->texPaths.push_back(sc.textures[i]), c->texUp = c->texPaths.size();
    }
    uploadedAny_ = false;  // entra entero en este fotograma
    uploadModels(*c);
    sc.placements[size_t(pi)].model = mi;
    if (size_t(pi) < c->palettes.size()) c->palettes[size_t(pi)].clear();
    bankStale_ = true;
    return true;
}

bool ExteriorView::setLook(uint32_t ref, int look, float since) {
    int pi;
    Cell* c = cellOfRef(ref, pi);
    if (!c) return false;
    f3::setObjectLook(c->data->scene, c->data->collision, c->doors, pi, look, since);
    return true;
}

const std::vector<f3::NifXform>* ExteriorView::deltas(const f3::CellScene* scene, int placement) const {
    for (const auto& [k, c] : cells_)
        if (c.data && &c.data->scene == scene) return c.doors.shapeDeltas(placement);
    return nullptr;
}

float ExteriorView::playGroup(uint32_t ref, int group, float since) {
    int pi;
    Cell* c = cellOfRef(ref, pi);
    return c ? c->doors.playGroup(c->data->scene, pi, group, since, &c->data->collision) : -1.0f;
}

void ExteriorView::lodApocalypse() {
    f3::setLodPostApocalypse(true);
    if (!streamer_) return;  // los que se carguen desde ahora ya salen destruidos
    const size_t n = streamer_->reloadLodObjects();
    XLOGI("exterior: Megatón destruida, %zu bloques de LOD otra vez", n);
}

bool ExteriorView::openRef(uint32_t ref, bool open, bool instant) {
    for (auto& [k, c] : cells_) {
        if (!c.data || c.data->kind != f3::ExteriorKind::Objects) continue;
        const auto& doors = c.data->scene.doors;
        for (size_t i = 0; i < doors.size(); ++i)
            if (doors[i].refId == ref) {
                DoorRef d;
                d.cell = k;
                d.index = int(i);
                if (!doors[i].teleport && doors[i].open != open) toggleDoor(d, instant);
                return true;
            }
    }
    // No es una puerta (las de Megaton son activadores): abierta, se quita de en medio
    int pi;
    Cell* c = cellOfRef(ref, pi);
    if (!c) return false;
    c->doors.setOpen(c->data->scene, c->data->collision, pi, open, instant);
    return true;
}

void ExteriorView::toggleDoor(const DoorRef& d, bool instant) {
    auto it = cells_.find(d.cell);
    if (!d.valid() || it == cells_.end()) return;
    f3::ExteriorCell& c = *it->second.data;
    if (size_t(d.index) >= c.scene.doors.size()) return;
    f3::Door& door = c.scene.doors[size_t(d.index)];
    door.open = !door.open;
    it->second.doors.setOpen(c.scene, c.collision, door.placement, door.open, instant);
}

bool ExteriorView::doorMoving(uint32_t ref) {
    int pi;
    const Cell* c = cellOfRef(ref, pi);
    return c && c->doors.swinging(pi);
}

void ExteriorView::animate(float dt) {
    const double t0 = nowMs();
    updateSky(dt);
    animTime_ += dt;
    waterTime_ += double(dt);
    for (auto& [k, c] : cells_)
        if (c.data) c.doors.update(c.data->scene, dt, &c.data->collision);
    perfAnimate_.add(nowMs() - t0);
}

void ExteriorView::updateFx(const f3::FxView& view, f3::FxFrame& frame, const f3::SceneFx::RegionColor& region) {
    // La celda del jugador primero: si se llega al tope de partículas, se quedan sin turno las de lejos
    fxOrder_.clear();
    for (auto& [k, c] : cells_) {
        if (!c.uploaded || !c.data || c.data->kind != f3::ExteriorKind::Objects) continue;
        const float dx = (float(c.data->x) + 0.5f) * f3::kExteriorCellSize - view.eye[0];
        const float dy = (float(c.data->y) + 0.5f) * f3::kExteriorCellSize - view.eye[1];
        fxOrder_.push_back({dx * dx + dy * dy, &c});
    }
    std::sort(fxOrder_.begin(), fxOrder_.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (auto& [d, c] : fxOrder_) {
        f3::exteriorSpotsAt(c->data->scene, sky_.hour(), region);
        const f3::CellScene& sc = c->data->scene;
        c->fx.update(sc, view, frame, [&](int t) {
            auto it = size_t(t) < sc.textures.size() ? textures_.find(sc.textures[size_t(t)]) : textures_.end();
            return it != textures_.end() ? it->second.id : 0u;
        }, region);
    }
}

uint32_t ExteriorView::cellFormId(int x, int y) const {
    if (!world_) return 0;
    const f3::Worldspace::CellInfo* ci = world_->cell(x, y);
    return ci && ci->cell ? ci->cell->formId : 0;
}

std::string ExteriorView::stats() const {
    size_t n[4] = {0, 0, 0, 0};
    for (const auto& [k, c] : cells_) n[size_t(c.data->kind)]++;
    // Memoria: texturas en la GPU (calculada) y memoria residente del proceso (CPU + GPU, la que cuenta el sistema)
    long rssPages = 0;
    if (FILE* f = std::fopen("/proc/self/statm", "r")) {
        long total = 0;
        if (std::fscanf(f, "%ld %ld", &total, &rssPages) != 2) rssPages = 0;
        std::fclose(f);
    }
    char b[400];
    std::snprintf(b, sizeof(b), "exterior%s: %zu celdas enteras, %zu solo terreno, %zu bloques LOD de terreno, %zu de edificios, "
                  "%zu modelos, %zu texturas (%zu MB), %zu pendientes, memoria del proceso %ld MB, %.0f ms cada celda entera",
                  !flying_ ? "" : high_ ? " (volando alto)" : " (volando bajo)", n[0], n[1], n[2], n[3], models_.size(), textures_.size(), texBytes_.load() >> 20,
                  streamer_ ? streamer_->pending() : size_t(0), rssPages * 4096 / (1024 * 1024), streamer_ ? streamer_->wholeMs() : 0.0);
    return b;
}

// ---------------------------------------------------------------- cielo

void ExteriorView::openSky() {
    float keep = sky_.hour();
    std::string err;
    if (!sky_.open(*esm_, world_->formId(), &err)) {
        XLOGI("cielo: %s; luz fija de mediodía", err.c_str());
    } else {
        if (skyOpened_) sky_.setHour(keep);  // al volver de un interior sigue la misma hora
        skyOpened_ = true;
        const f3::WeatherDef* w = sky_.weather(sky_.state().weather);
        XLOGI("cielo: clima %s, %zu tiempos, son las %.1f (escala %.0f), tiempo %s", sky_.climate().editorId.c_str(),
              sky_.climate().weathers.size(), double(sky_.hour()), double(sky_.timeScale), w ? w->editorId.c_str() : "-");
    }
    skyCellX_ = skyCellY_ = 1 << 30;
    skyAudioWait_ = 0;
    loadClouds();
}

void ExteriorView::updateSky(float dt) {
    if (!active_) return;
    uint32_t before = sky_.state().weather;
    sky_.update(dt);
    sky_.apply(light_);
    for (int k = 0; k < 3; ++k) fullSun_[k] = light_.directional[k], fullSun_[3 + k] = light_.directionalG[k];
    for (int k = 0; k < 3; ++k) light_.directional[k] *= sunSeen_, light_.directionalG[k] *= sunSeen_;
    const f3::SkyState& st = sky_.state();
    if (st.weather != before) {
        const f3::WeatherDef* w = sky_.weather(st.weather);
        XLOGI("cielo: cambia el tiempo a %s a las %.1f", w ? w->editorId.c_str() : "-", double(st.hour));
    }
    // Sonido: la hora y la clase del tiempo para los sonidos de región, y el bucle del WTHR (viento, lluvia)
    skyAudioWait_ -= dt;
    if (skyAudioWait_ <= 0) {
        skyAudioWait_ = 1.0f;
        uint32_t loop = 0;
        if (const f3::WeatherDef* w = sky_.weather(st.weather))
            for (const auto& snd : w->sounds)
                if (snd.type != 3) { loop = snd.sound; break; }  // 3 sería un trueno: ningún tiempo del juego ni de sus DLC trae uno
        f3a::sky(st.hour, st.classification, loop);
    }
    if (frames_ % 800 == 400) {
        const f3::WeatherDef* w = sky_.weather(st.weather);
        XLOGI("cielo: %.2f h, %s (transición %.2f), sol z %+.2f, niebla %.0f-%.0f^%.2f", double(st.hour),
              w ? w->editorId.c_str() : "-", double(st.transition), double(st.sunPos[2]), double(st.fogNear),
              double(st.fogFar), double(st.fogPower));
    }
}

GLuint ExteriorView::skyTexture(const std::string& path) {
    if (path.empty() || !data_) return 0;
    auto it = skyTex_.find(path);
    if (it != skyTex_.end()) return it->second;
    GLuint id = 0;
    std::vector<uint8_t> buf;
    f3::Image img;
    if (data_->read(path, buf)) {
        if (!s3tc_ || !f3::ddsBlocks(buf.data(), buf.size(), img, 1024)) f3::decodeDds(buf.data(), buf.size(), img, 1024);
    }
    if (img.width > 0) {
        glGenTextures(1, &id);
        glBindTexture(GL_TEXTURE_2D, id);
        if (img.dxt) {
            constexpr GLenum kSrgbDxt1A = 0x8C4D, kSrgbDxt3 = 0x8C4E, kSrgbDxt5 = 0x8C4F;
            GLenum fmt = img.dxt == 1 ? kSrgbDxt1A : img.dxt == 3 ? kSrgbDxt3 : kSrgbDxt5;
            size_t off = 0;
            int w = img.width, h = img.height;
            for (size_t m = 0; m < img.mipSizes.size(); ++m) {
                glCompressedTexImage2D(GL_TEXTURE_2D, GLint(m), fmt, w, h, 0, GLsizei(img.mipSizes[m]), img.blocks.data() + off);
                off += img.mipSizes[m];
                w = w > 1 ? w / 2 : 1;
                h = h > 1 ? h / 2 : 1;
            }
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, GLint(img.mipSizes.size()) - 1);
        } else {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_SRGB8_ALPHA8, img.width, img.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, img.rgba.data());
            glGenerateMipmap(GL_TEXTURE_2D);
        }
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        // El sol y su brillo no se repiten; las nubes y las estrellas, sí
        bool clamp = path.find("\\sun") != std::string::npos;
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, clamp ? GL_CLAMP_TO_EDGE : GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, clamp ? GL_CLAMP_TO_EDGE : GL_REPEAT);
    } else {
        XLOGE("cielo: no se pudo cargar %s", path.c_str());
    }
    skyTex_[path] = id;
    return id;
}

void ExteriorView::loadClouds() {
    if (cloudsLoaded_ || !data_) return;
    cloudsLoaded_ = true;
    std::vector<uint8_t> buf;
    f3::NifModel m;
    std::string err;
    {
        // Cómo reparte el cielo sus colores con la altura (colores de los vértices del modelo del juego)
        f3::NifModel dm;
        f3::SkyDome dome;
        if (data_->read("meshes\\sky\\atmosphere.nif", buf) && f3::loadNif(buf.data(), buf.size(), dm, &err) &&
            !dm.shapes.empty() && f3::buildSkyDome(dm.shapes[0], dome)) {
            sky_.setDome(dome);
            XLOGI("cielo: reparto de colores de atmosphere.nif, %d filas", dome.n);
        } else {
            XLOGI("cielo: sin meshes\\sky\\atmosphere.nif: degradado propio");
        }
    }
    if (!data_->read("meshes\\sky\\clouds.nif", buf) || !f3::loadNif(buf.data(), buf.size(), m, &err)) {
        XLOGE("cielo: sin meshes\\sky\\clouds.nif (%s): sin nubes", err.c_str());
        return;
    }
    // Las capas del WTHR van en este orden (DNAM, CNAM, ANAM, BNAM)
    static const char* names[4] = {"clouddome", "horizonlayerclear", "horizonlayerovercast", "lowerlayer"};
    for (int l = 0; l < 4; ++l) {
        const f3::NifShape* sh = nullptr;
        for (const f3::NifShape& c : m.shapes) {
            std::string n = c.name;
            for (char& ch : n) ch = char(std::tolower(uint8_t(ch)));
            if (n.rfind(names[l], 0) == 0) sh = &c;
        }
        if (!sh && size_t(l) < m.shapes.size()) sh = &m.shapes[size_t(l)];
        if (!sh || sh->positions.empty() || sh->indices.empty()) continue;
        size_t nv = sh->positions.size() / 3;
        std::vector<uint8_t> v(nv * 24);
        for (size_t i = 0; i < nv; ++i) {
            uint8_t* o = v.data() + i * 24;
            std::memcpy(o, &sh->positions[i * 3], 12);
            float uv[2] = {0, 0};
            if (sh->uvs.size() >= (i + 1) * 2) { uv[0] = sh->uvs[i * 2]; uv[1] = sh->uvs[i * 2 + 1]; }
            std::memcpy(o + 12, uv, 8);
            for (int k = 0; k < 4; ++k) o[20 + k] = sh->colors.size() >= (i + 1) * 4 ? sh->colors[i * 4 + k] : 255;
        }
        CloudMesh& cm = clouds_[l];
        glGenVertexArrays(1, &cm.vao);
        glBindVertexArray(cm.vao);
        glGenBuffers(1, &cm.vbo);
        glBindBuffer(GL_ARRAY_BUFFER, cm.vbo);
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(v.size()), v.data(), GL_STATIC_DRAW);
        glGenBuffers(1, &cm.ibo);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, cm.ibo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(sh->indices.size() * 2), sh->indices.data(), GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 24, (void*)0);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 24, (void*)12);
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, 24, (void*)20);
        glBindVertexArray(0);
        cm.count = GLsizei(sh->indices.size());
    }
}

void ExteriorView::drawSky(const float vp[16], const float eye[3]) {
    const f3::SkyState& st = sky_.state();
    const f3::ClimateDef& cl = sky_.climate();
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glUseProgram(skyProg_);
    glUniformMatrix4fv(su_.vp, 1, GL_FALSE, vp);
    glUniform3fv(su_.eye, 1, eye);
    glUniform3fv(su_.upper, 1, st.skyUpper);
    glUniform3fv(su_.lower, 1, st.skyLower);
    glUniform3fv(su_.horizon, 1, st.horizon);
    glUniform3fv(su_.fogColor, 1, st.fogColor);
    glUniform3fv(su_.sunPos, 1, st.sunPos);
    glUniform3fv(su_.sunColor, 1, st.sunColor);
    glUniform1f(su_.sunVis, st.sunVisible);
    glUniform1f(su_.stars, st.stars);
    glUniform4fv(su_.grade, 1, st.grade); glUniform1f(su_.gradeOff, st.gradeOff);
    glUniform1i(su_.domeN, st.dome ? st.dome->n : 0);
    if (st.dome && st.dome->n > 1) {
        glUniform1fv(su_.domeS, st.dome->n, st.dome->s);
        glUniform4fv(su_.domeW, st.dome->n, &st.dome->w[0][0]);
    }
    GLuint sun = st.sunVisible > 0 ? skyTexture(cl.sunTex) : 0;
    GLuint glare = st.sunVisible > 0 ? skyTexture(cl.glareTex) : 0;
    GLuint stars = st.stars > 0 ? skyTexture("textures\\sky\\skystars.dds") : 0;
    const GLuint moon = st.moon > 0 ? skyTexture(f3::moonTexture(st.moonPhase)) : 0;
    const GLuint shadow = moon ? skyTexture("textures\\sky\\moonshadow.dds") : 0;
    glUniform1i(su_.hasSun, sun ? 1 : 0);
    glUniform1i(su_.hasGlare, glare ? 1 : 0);
    glUniform1i(su_.hasStars, stars ? 1 : 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, sun ? sun : fallbackTex_);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, glare ? glare : fallbackTex_);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, stars ? stars : fallbackTex_);
    glUniform1f(su_.moon, shadow ? st.moon : 0.0f);
    if (shadow) {
        glUniform3fv(su_.moonDir, 1, st.moonDir);
        glUniform3fv(su_.moonRight, 1, st.moonRight);
        glUniform3fv(su_.moonUp, 1, st.moonUp);
        glActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, moon);
        glActiveTexture(GL_TEXTURE4);
        glBindTexture(GL_TEXTURE_2D, shadow);
    }
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(skyVao_);
    glDrawElements(GL_TRIANGLES, 36, GL_UNSIGNED_SHORT, nullptr);

    // Nubes: primero las del tiempo anterior (se van) y encima las del actual
    bool any = false;
    for (const auto& c : st.clouds) any |= c.alpha > 0;
    if (any && cloudProg_) {
        glUseProgram(cloudProg_);
        glUniformMatrix4fv(cu_.vp, 1, GL_FALSE, vp);
        glUniform3fv(cu_.eye, 1, eye);
        glUniform4fv(cu_.grade, 1, st.grade); glUniform1f(cu_.gradeOff, st.gradeOff);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        for (int set = 1; set >= 0; --set)
            for (int l = 0; l < 4; ++l) {
                const f3::SkyState::Cloud& c = st.clouds[set * 4 + l];
                if (c.alpha <= 0 || !clouds_[l].count) continue;
                GLuint t = skyTexture(c.tex);
                if (!t) continue;
                glBindTexture(GL_TEXTURE_2D, t);
                glUniform1f(cu_.scroll, c.scroll);
                glUniform3fv(cu_.color, 1, c.color);
                glUniform1f(cu_.alpha, c.alpha);
                glBindVertexArray(clouds_[l].vao);
                glDrawElements(GL_TRIANGLES, clouds_[l].count, GL_UNSIGNED_SHORT, nullptr);
            }
        glDisable(GL_BLEND);
    }
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glBindVertexArray(0);
}

// ---------------------------------------------------------------- la ballena

bool ExteriorView::loadWhale() {
    if (wh_.tried) return wh_.count > 0;
    wh_.tried = true;
    const f3::NifModel* m = f3::origamiModel("whale");
    std::vector<uint8_t> dds;
    f3::Image img;
    if (!m || m->shapes.empty() || !f3::origamiFile("textures\\origami\\whale.dds", &dds) || !f3::decodeDds(dds.data(), dds.size(), img, 1024)) {
        XLOGE("ballena: no está la figura");
        return false;
    }
    bool ok = false;
    wh_.prog = link(kWhaleVs, fxgl::expand(kWhaleFs).c_str(), &ok);
    if (!ok) return false;
    auto U = [&](const char* n) { return glGetUniformLocation(wh_.prog, n); };
    wh_.vp = U("uVp"), wh_.model = U("uModel"), wh_.eye = U("uEye"), wh_.time = U("uTime"), wh_.ambient = U("uAmbient"), wh_.sun = U("uSun"), wh_.sunDir = U("uSunDir");
    wh_.fogColor = U("uFogColor"), wh_.fog = U("uFog"), wh_.alpha = U("uAlpha"), wh_.grade = U("uGrade"), wh_.gradeOff = U("uGradeOff");
    glUseProgram(wh_.prog);
    glUniform1i(U("uTex"), 0);
    glUniform1i(U("uNumber"), 1);
    const f3::NifShape& s = m->shapes[0];
    const size_t n = s.positions.size() / 3;
    std::vector<float> v;
    v.reserve(n * 8);
    for (size_t i = 0; i < n; ++i) {
        v.insert(v.end(), &s.positions[i * 3], &s.positions[i * 3] + 3);
        v.insert(v.end(), &s.normals[i * 3], &s.normals[i * 3] + 3);
        v.insert(v.end(), &s.uvs[i * 2], &s.uvs[i * 2] + 2);
    }
    glGenVertexArrays(1, &wh_.vao);
    glBindVertexArray(wh_.vao);
    glGenBuffers(1, &wh_.vbo);
    glBindBuffer(GL_ARRAY_BUFFER, wh_.vbo);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(v.size() * 4), v.data(), GL_STATIC_DRAW);
    glGenBuffers(1, &wh_.ibo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, wh_.ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(s.indices.size() * 2), s.indices.data(), GL_STATIC_DRAW);
    const GLint size[3] = {3, 3, 2};
    const size_t from[3] = {0, 12, 24};
    for (GLuint a = 0; a < 3; ++a) {
        glEnableVertexAttribArray(a);
        glVertexAttribPointer(a, size[a], GL_FLOAT, GL_FALSE, 32, reinterpret_cast<const void*>(from[a]));
    }
    glBindVertexArray(0);
    auto texture = [](GLuint& id, GLenum inside, int w, int h, GLenum format, const void* pixels) {
        if (!id) glGenTextures(1, &id);
        glBindTexture(GL_TEXTURE_2D, id);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GLint(inside), w, h, 0, format, GL_UNSIGNED_BYTE, pixels);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glGenerateMipmap(GL_TEXTURE_2D);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    };
    glActiveTexture(GL_TEXTURE0);
    texture(wh_.tex, GL_SRGB8_ALPHA8, img.width, img.height, GL_RGBA, img.rgba.data());
    const uint8_t none[1] = {0};
    const uint8_t* number = f3::whaleNumber(whale_->digit);
    if (!number) XLOGE("ballena: no están las cifras");
    texture(wh_.number, GL_R8, number ? f3::kNumberWide : 1, number ? f3::kNumberHigh : 1, GL_RED, number ? number : none);
    wh_.digit = whale_->digit;
    wh_.count = GLsizei(s.indices.size());
    XLOGI("ballena: %d triángulos, con un %d", int(wh_.count / 3), wh_.digit);
    return true;
}

// Detrás del cielo pintado y tapada por el terreno. Se funde con el cielo que haya, así que primero va su profundidad: que no se le
// vea el otro costado a través del papel
void ExteriorView::drawWhale(const float vp[16], const float eye[3]) {
    const float haze = whale_ ? whale_->haze() : 0;
    if (haze <= 0.004f) {
        if (!whale_ || !whale_->on) {  // ya se ha ido: solo pasa una vez, así que no se queda nada en la GPU
            if (wh_.vao) glDeleteVertexArrays(1, &wh_.vao), glDeleteBuffers(1, &wh_.vbo), glDeleteBuffers(1, &wh_.ibo);
            for (GLuint t : {wh_.tex, wh_.number}) if (t) glDeleteTextures(1, &t);
            if (wh_.prog) glDeleteProgram(wh_.prog);
            wh_ = {};
        }
        return;
    }
    if (!loadWhale()) return;
    const f3::SkyState& st = sky_.state();
    float m[16];
    whale_->matrix(m);
    glUseProgram(wh_.prog);
    glUniformMatrix4fv(wh_.vp, 1, GL_FALSE, vp);
    glUniformMatrix4fv(wh_.model, 1, GL_FALSE, m);
    glUniform3fv(wh_.eye, 1, eye);
    glUniform1f(wh_.time, whale_->t);
    glUniform3fv(wh_.ambient, 1, st.ambientG);
    glUniform3fv(wh_.sun, 1, st.sunlightG);
    glUniform3fv(wh_.sunDir, 1, st.sunDir);
    glUniform3fv(wh_.fogColor, 1, st.fogColor);
    glUniform3f(wh_.fog, st.fogNear, st.fogFar, st.fogPower);
    glUniform1f(wh_.alpha, haze);
    glUniform4fv(wh_.grade, 1, st.grade);
    glUniform1f(wh_.gradeOff, st.gradeOff);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, wh_.number);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, wh_.tex);
    glBindVertexArray(wh_.vao);
    glDisable(GL_CULL_FACE);  // es papel
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDrawElements(GL_TRIANGLES, wh_.count, GL_UNSIGNED_SHORT, nullptr);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthFunc(GL_LEQUAL);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDrawElements(GL_TRIANGLES, wh_.count, GL_UNSIGNED_SHORT, nullptr);
    glDisable(GL_BLEND);
    glDepthFunc(GL_LESS);
    glEnable(GL_CULL_FACE);
    glBindVertexArray(0);
    drawCalls_ += 2, triangles_ += size_t(wh_.count / 3) * 2;
}

// ---------------------------------------------------------------- personajes y luces

void ExteriorView::setLights(GLint count, GLint pos, GLint color, GLint radius, const f3::CellScene& sc,
                             const int* lights, int n, const float center[3], float reach) {
    float lp[8 * 3], lc[8 * 3], lr[8];
    int k = 0;
    for (int i = 0; i < n && k < 8; ++i) {
        if (lights[i] < 0 || size_t(lights[i]) >= sc.lights.size()) continue;
        const f3::PointLight& L = sc.lights[size_t(lights[i])];
        std::memcpy(&lp[k * 3], L.pos, 12);
        const float level = std::pow(f3::lightLevel(L, waterTime_), 2.2f);  // las que parpadean; aquí el color va en lineal
        for (int c = 0; c < 3; ++c) lc[k * 3 + c] = L.color[c] * level;
        lr[k] = L.radius;
        ++k;
    }
    if (flashes_ && !flashes_->empty()) k = addFlashes(*flashes_, center, reach, k, lp, lc, lr, true);
    glUniform1i(count, k);
    if (k > 0) {
        glUniform3fv(pos, k, lp);
        glUniform3fv(color, k, lc);
        glUniform1fv(radius, k, lr);
    }
}

bool ExteriorView::flashReaches(const float center[3], float reach) const {
    if (flashes_)
        for (const f3::PointLight& L : *flashes_) {
            const float d[3] = {L.pos[0] - center[0], L.pos[1] - center[1], L.pos[2] - center[2]}, r = L.radius + reach;
            if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] <= r * r) return true;
        }
    return false;
}

// Pose de los personajes de las celdas cercanas: su animación de reposo en bucle (como en los interiores). Los
// cercanos, cada fotograma; los lejanos, y los que no se ven, de vez en cuando (no se nota y ahorra CPU).
void ExteriorView::animateFaces(const float eye[3], float dt) {
    std::vector<FaceNear> near;
    for (auto& [k, c] : cells_) {
        if (!c.uploaded || !c.data || c.data->kind != f3::ExteriorKind::Objects || c.data->scene.rigs.empty()) continue;
        const f3::CellScene& sc = c.data->scene;
        for (const f3::Placement& p : sc.placements) {
            if (!p.actor || p.hidden || p.model < 0 || size_t(p.model) >= c.models.size() || size_t(p.model) >= sc.modelKeys.size()) continue;
            const Model* m = c.models[size_t(p.model)];
            FaceNear n;
            if (!m || !faceIsNear(p.refId, &p.m[12], eye, n)) continue;
            n.model = m, n.key = &sc.modelKeys[size_t(p.model)];
            for (const Shape& g : m->shapes)
                if (g.skinned && g.vbo) n.shapes.push_back({g.shape, g.vbo});
            near.push_back(std::move(n));
        }
    }
    faceAnimNear(near, dt);
}

void ExteriorView::poseActors(const EyesView& eyes, const std::function<bool(uint32_t)>& fighting) {
    ++animFrame_;
    float eye[3] = {0, 0, 0};
    bool haveEye = lastEyeValid_;
    if (haveEye) std::memcpy(eye, lastEye_, sizeof(eye));
    std::vector<f3::NifXform> world, pal;
    for (auto& [k, c] : cells_) {
        if (!c.uploaded || !c.data || c.data->kind != f3::ExteriorKind::Objects) continue;
        const f3::CellScene& sc = c.data->scene;
        if (sc.rigs.empty()) continue;
        if (c.palettes.size() != sc.placements.size()) c.palettes.resize(sc.placements.size());
        for (size_t pi = 0; pi < sc.placements.size(); ++pi) {
            const f3::Placement& p = sc.placements[pi];
            int ri = p.actor && !p.hidden && size_t(p.model) < sc.modelRig.size() ? sc.modelRig[size_t(p.model)] : -1;
            const Model* m = size_t(p.model) < c.models.size() ? c.models[size_t(p.model)] : nullptr;
            if (ri < 0 || !m) continue;
            auto& out = c.palettes[pi];
            if (haveEye && !out.empty()) {
                float dx = p.center[0] - eye[0], dy = p.center[1] - eye[1];
                float d2 = dx * dx + dy * dy;
                unsigned every = d2 < kActorNear * kActorNear ? 1 : d2 < kActorMid * kActorMid ? 2 : 8;
                if (every < 8) every = std::max(every, eyes.poseEvery(p.center, p.radius, eye, fighting && fighting(p.refId)));
                if ((animFrame_ + unsigned(pi)) % every != 0) continue;
            }
            if (!actorPose || !actorPose(sc, int(pi), world))
                f3::rigWorld(sc.rigs[size_t(ri)], animTime_ + p.animPhase, world);
            c.fx.setBones(sc, int(pi), world);
            if (onPose) onPose(sc, int(pi), *sc.rigs[size_t(ri)].skeleton, world);
            const f3::NifModel& nm = sc.models[size_t(p.model)];
            out.resize(nm.shapes.size());
            for (const Shape& g : m->shapes) {
                if (!g.skinned || g.shape < 0 || size_t(g.shape) >= nm.shapes.size()) continue;
                f3::skinPalette(nm.shapes[size_t(g.shape)].skin, world, pal);
                std::vector<float>& rows = out[size_t(g.shape)];
                rows.resize(pal.size() * 12);
                for (size_t b = 0; b < pal.size(); ++b)
                    for (int i = 0; i < 3; ++i) {
                        float* r = &rows[b * 12 + size_t(i) * 4];
                        for (int cc = 0; cc < 3; ++cc) r[cc] = pal[b].s * pal[b].r[i * 3 + cc];
                        r[3] = pal[b].t[i];
                    }
            }
        }
    }
}

}  // namespace f3x
