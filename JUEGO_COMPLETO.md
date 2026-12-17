# Juego completo: estado

Rama `claude/juego-completo-2055d0` (sale de `claude/inicio-completo`, 91a2557). Lo que el juego necesita al salir del
Refugio 101. Cada bloque se valida en el PC, se sube y se pasa al siguiente.

Comprobación de siempre: `f3info partida <Fallout3.esm> 2600 --hasta MS16` tiene que llegar a `SetStage CG04 200`
(segundo 1644 en la partida normal).

| Bloque | Estado |
|---|---|
| 1. Guardar y cargar | Hecho en el PC; el APK compila; **falta probarlo en las gafas** |
| 2. Navegación (NAVM, A*) | Pendiente |
| 3. Mundo de misiones fuera del Refugio | Pendiente |
| 4. Sistemas del jugador | Pendiente |

## 1. Guardar y cargar

- `src/world/savegame.*`: formato propio `.f3q` (cabecera, versión, CRC y secciones). Cada clase tiene un solo
  `persist()` que vale para escribir y leer. De las referencias solo se guardan las que han cambiado (huella del estado
  recién leído del ESM). Guardar → cargar → guardar da los mismos bytes.
- En las gafas: `files/partidas/`. Guardado automático al cambiar de celda y con `Autosave` (auto1 a auto3). A mano: Pip-Boy,
  DATOS, PARTIDA. En el selector, «Continuar la última partida guardada». Al morir se carga la última.
- Comprobar: `partida ... --guardar <s> <fichero>`, `--cargar <fichero>`, `--guardar-cada <s>` (ida y vuelta en marcha).
- Al cambiar un `persist()`, subir `kSaveVersion`: las partidas de otra versión no se cargan.

## Zona exterior

En un exterior, GameWorld lleva 5x5 celdas alrededor del jugador (`here()`, `sameSpace()`). Las referencias persistentes
del mundo se sitúan por su posición. En las gafas, los cambios de celda de la partida se apuntan (`app.move`) y se hacen
entre sistemas. Las puertas con destino pasan por `GameWorld::useTeleportDoor`.
