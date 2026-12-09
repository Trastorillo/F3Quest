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
| Partida nueva jugable (CG00): mundo del juego, diálogo con voz y subtítulos, mensajes, NPC ocultos hasta que el guion los activa | Claude (hilo partida-nueva) | `claude/partida-nueva-f76925` | Falta probar en las gafas; luego se fusiona en `main` | `src/world/game_world.*`, `src/world/quest.*`, `src/script/*`, `android/main.cpp` |

## Hecho en ramas, pendiente de entrar en `main`

Todo esto va dentro de `claude/partida-nueva-f76925` y entrará en `main` con ella:

- Cuerpo del jugador, salto, colisión con personajes, arma, piernas al andar (`claude/cuerpo-salto`).
- Exteriores: texturas DXT en la GPU y paredes de las celdas vecinas (`claude/project-thread-54t8p0`).
- Inicio del juego fases 1 y 2: lectores de misiones/diálogos/guiones e intérprete (`claude/project-thread-udgvpe`).

## Descartado (solo como referencia)

- `claude/puertas-exterior-40aace`: hizo la partida nueva por duplicado. No se fusiona.

## Pendientes (sin asignar, por orden)

1. CG01–CG04: el resto de la infancia en el Refugio (paquetes de IA, G.O.A.T., huida con combate).
2. Caras con FaceGen y editor de cara (`ShowRaceMenu`).
3. Criaturas: comprobarlas en las gafas (`f3info creatures`).
4. Menú del Pip-Boy sobre el modelo del brazo.
5. Sonido: pasos, reverberación, radio.
6. Vídeos de los saltos de tiempo (ahora, un cartel con texto).
