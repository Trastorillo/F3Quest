# Tareas de F3Quest

Tablero común para que dos personas (o dos hilos de Claude) no hagan lo mismo a la vez. **Antes de empezar algo,
mira aquí; si no está, apúntalo con tu nombre y tu rama.**

## Normas

1. **Una tarea, una rama, que sale de `main`.** Nada de ramas que salen de otras ramas sin fusionar.
2. **Al terminar, se para.** Se prueba en las gafas; si va bien, se fusiona en `main` y se marca aquí. El siguiente
   paso se apunta en «Pendientes», no se empieza por su cuenta.
3. **Cada tarea dice qué ficheros toca.** Dos tareas en curso no tocan los mismos ficheros.
4. Los hilos de Claude los reparte una sola sesión coordinadora; un hilo no abre otros hilos.
5. Nada del juego en el repositorio (`.gitignore` lo bloquea) y nada de código cerrado (ver `AGRADECIMIENTOS.md`).

## En curso

| Tarea | Quién | Rama | Estado | Ficheros |
|---|---|---|---|---|
| CG01 «Baby Steps»: del final de CG00 al primer año (pantalla del salto de tiempo, jugador bebé, paquetes de IA mínimos) | Claude (hilo cg01) | `claude/cg01-48f73e` | Hecho en el PC (`f3info partida` llega a `SetStage CG02 0`); APK instalado, falta probarlo en las gafas | `src/world/game_world.*`, `src/script/quest_runtime.cpp`, `android/main.cpp`, `android/game_vr.*`, `tools/f3script.cpp` |
| Exterior jugable: 1) clima y hora ✔; 2) NPC y criaturas animados y luces ✔; 3) árboles lejanos, LOD y suelo ✔ (los tres, falta probarlos en las gafas); 4) rendimiento | Claude (hilo exterior) | `claude/exterior-016dce` | Bloques 1, 2 y 3 hechos, esperando prueba | `src/world/exterior.*`, `src/world/weather.*`, `android/exterior_gl.*`, `src/audio/*`, `android/audio_android.*`, `tools/*`, `EXTERIORES.md` |
| Personaje: valores de actor (S.P.E.C.I.A.L., habilidades, salud, PA, nivel), inventario y contenedores, libro S.P.E.C.I.A.L., habilidades destacadas y Pip-Boy (ESTADO, OBJETOS, DATOS) | Claude (hilo personaje) | `claude/personaje-808f29` | Hecho en el PC (`f3info personaje`, `stats`, `inventario`, `menu`); APK compila; faltan los enganches en `game_world`/`main.cpp` (los hace infancia) y probarlo en las gafas | `src/world/player_stats.*`, `inventory.*`, `character.*`, `char_menus.*`, `esm_text.h`, `player_body.*` (solo la API de la ropa), `android/pipboy.*`, `tools/f3personaje.cpp` |
| Combate de la infancia (CG02 escopeta de aire comprimido y cucaracha; CG04 cucarachas, guardias, porra y pistola): armas del jugador, daño por huesos, muerte, IA, `CombatHooks` | Claude (hilo combate) | `claude/combate-f4b3ec` | Hecho en el PC (`f3info armas`, `f3info combate`); la APK compila; falta enchufarlo en `main.cpp`/`GameWorld` (lo hace infancia) y probarlo en las gafas | `src/world/weapon.*`, `src/world/combat*.*`, `src/world/collision.*` (rayos), `src/world/player_body.*` (arma), `android/combat_vr.*`, `tools/f3combat.cpp` |
| Caras con FaceGen y editor de cara (`ShowRaceMenu`): EGM en cabeza, ojos y sombreros; textura horneada (facemods del juego o EGT); AgeRace/SetPCYoung/MatchRace/MatchFaceGeometry en `FaceState`; editor en VR con vista previa 3D | Claude (hilo caras) | `claude/caras-13c4cb` | Hecho en el PC (`f3info facegen ... --png`, `f3info caraeditor`); el APK compila. Falta que infancia enchufe `RaceMenuVr` y probarlo en las gafas | `src/world/facegen.*`, `src/world/face_editor.*`, `src/world/actor.*`, `android/race_menu.*`, `tools/f3info_facegen.cpp`; una línea en `CMakeLists.txt`, `android/CMakeLists.txt` y `tools/f3info.cpp`; `GameData::putGenerated` en `src/world/cell.*` |
| Comienzo completo hasta salir del Refugio: rama de integración (CG01 + exterior + infancia + personaje + combate + caras) | Coordinador | `claude/inicio-completo` | 12 dic.: fusionadas y enchufadas; `f3info partida` llega de CG00 a CG04 200 (fuera del Refugio). Terminales, sentarse, paso entre puertas y arma equipada en la mano. 17 dic.: voces de las conversaciones (`Fallout - MenuVoices.bsa`), libro de CG01, jugadora mujer, y el cuerpo se rehace con la ropa, el sexo y la edad. Falta probarlo en las gafas | `android/main.cpp`, `android/game_vr.*`, `src/world/game_world.*`, `tools/f3script.cpp` |
| Juego completo tras el Refugio: guardar y cargar, navegación, mundo de misiones fuera y sistemas del jugador (estado en `JUEGO_COMPLETO.md`) | Claude (hilo juego completo) | `claude/juego-completo-2055d0` | Los cuatro bloques hechos en el PC; el APK compila; falta probar en las gafas | `src/world/savegame.*`, `src/world/navmesh.*`, `src/world/game_world.*`, `src/script/*`, `android/main.cpp`, `android/game_vr.*`, `android/exterior_gl.*`, `tools/f3script.cpp` |

## Hecho y en `main`

- 9 dic. 2026 — Partida nueva jugable (CG00): mundo del juego, diálogo con voz y subtítulos, mensajes, NPC ocultos
  hasta que el guion los activa, recorte por frustum y foveación. Probada en las gafas. Entraron con ella el cuerpo
  del jugador y el salto (`claude/cuerpo-salto`), las texturas DXT de exteriores (`claude/project-thread-54t8p0`) y
  las fases 1 y 2 de los guiones (`claude/project-thread-udgvpe`).

## Descartado (solo como referencia)

- `claude/puertas-exterior-40aace`: hizo la partida nueva por duplicado. No se fusiona.

## Pendientes (sin asignar, por orden)

1. CG02–CG04: el resto de la infancia en el Refugio (cumpleaños, G.O.A.T., huida con combate).
2. Estaciones de metro a las que no se puede entrar desde el Yermo: sin colisión en el punto de llegada (8 de
   185 interiores; lista en `EXTERIORES.md`).
3. Caras con FaceGen y editor de cara (`ShowRaceMenu`).
4. Criaturas: comprobarlas en las gafas (`f3info creatures`).
5. Menú del Pip-Boy sobre el modelo del brazo.
6. Sonido: pasos, reverberación, radio.
7. Vídeos de los saltos de tiempo (ahora, un cartel con texto).
