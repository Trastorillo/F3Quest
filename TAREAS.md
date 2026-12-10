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
| CG01 «Baby Steps»: del final de CG00 al primer año (pantalla del salto de tiempo, jugador bebé, paquetes de IA mínimos) | Claude (hilo cg01) | `claude/cg01-*` | En curso | `src/world/game_world.*`, `src/script/*`, `android/main.cpp` |
| Mundo exterior completo: clima y hora (CLMT/WTHR, cielo), NPC animados y luces fuera, árboles y huecos del LOD, sonido según hora y clima | Claude (hilo exterior) | `claude/exterior-*` | En curso | `src/world/exterior.*`, `android/exterior_gl.*`, `src/world/weather.*`, `src/audio/*`, `android/audio_android.*` |
| Comienzo completo hasta salir del Refugio: rama de integración (CG01 + exterior + lo de abajo) | Coordinador | `claude/inicio-completo` | Juntando ramas; prueba en las gafas al final | — |
| CG02–CG04: cumpleaños, G.O.A.T., huida hasta salir del Refugio | Claude (hilo infancia) | `claude/infancia-*` | En curso | `src/world/game_world.*`, `src/script/*`, `src/world/quest.*`, `android/main.cpp`, `android/game_vr.*`, cabecera de enganches |
| Personaje: SPECIAL, habilidades, inventario, libro S.P.E.C.I.A.L., habilidades destacadas, Pip-Boy | Claude (hilo personaje) | `claude/personaje-*` | En curso | `src/world/player_stats.*`, `src/world/inventory.*`, `android/pipboy.*` |
| Combate: armas, daño, muerte, IA de combate | Claude (hilo combate) | `claude/combate-*` | En curso | `src/world/combat*.*`, parte del arma en `player_body.*`, rayos en `collision.*` |
| Caras FaceGen y editor de cara (`ShowRaceMenu`) | Claude (hilo caras) | `claude/caras-*` | En curso | `src/world/facegen.*`, `android/race_menu.*`, `src/world/actor.*` |

## Hecho y en `main`

- 9 dic. 2026 — Partida nueva jugable (CG00): mundo del juego, diálogo con voz y subtítulos, mensajes, NPC ocultos
  hasta que el guion los activa, recorte por frustum y foveación. Probada en las gafas. Entraron con ella el cuerpo
  del jugador y el salto (`claude/cuerpo-salto`), las texturas DXT de exteriores (`claude/project-thread-54t8p0`) y
  las fases 1 y 2 de los guiones (`claude/project-thread-udgvpe`).

## Descartado (solo como referencia)

- `claude/puertas-exterior-40aace`: hizo la partida nueva por duplicado. No se fusiona.

## Pendientes (sin asignar, por orden)

1. CG02–CG04: el resto de la infancia en el Refugio (cumpleaños, G.O.A.T., huida con combate).
2. Caras con FaceGen y editor de cara (`ShowRaceMenu`).
3. Criaturas: comprobarlas en las gafas (`f3info creatures`).
4. Menú del Pip-Boy sobre el modelo del brazo.
5. Sonido: pasos, reverberación, radio.
6. Vídeos de los saltos de tiempo (ahora, un cartel con texto).
