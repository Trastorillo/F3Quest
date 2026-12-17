# Juego completo: estado

Rama `claude/juego-completo-2055d0` (sale de `claude/inicio-completo`, 91a2557). Lo que el juego necesita al salir del
Refugio 101. Cada bloque se valida en el PC, se sube y se pasa al siguiente.

Comprobación de siempre: `f3info partida <Fallout3.esm> 2600 --hasta MS16` tiene que llegar a `SetStage CG04 200`
(segundo 1837 en la partida normal desde que los personajes andan por la malla).

| Bloque | Estado |
|---|---|
| 1. Guardar y cargar | Hecho en el PC; el APK compila; **falta probarlo en las gafas** |
| 2. Navegación (NAVM, A*) | Hecho en el PC; el APK compila; **falta probarlo en las gafas** |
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

## 2. Navegación

- `src/world/navmesh.*`: mallas NAVM (leídas al usarlas), A* por triángulos con los enlaces NVEX entre mallas y embudo.
  `f3info nav <esm>` prueba todas las puertas: 0,07 ms por camino en interiores, 0,5 en exteriores. Los que no llegan son
  zonas separadas de verdad (Rivet City, torres SatCom).
- `GameWorld::walkStep`: los paquetes de IA andan por la malla, abren las puertas que encuentran y cruzan a otras
  celdas (`passDoor`). Si el camino no llega, esperan 8 s y aparecen en el destino (sale en la traza).
- El combate pide su camino con `WorldQuery::navStep`. La animación de andar y correr la lleva `CombatWorld::walking`.
- `CombatWorld` lleva varias escenas a la vez (`addArea`/`removeArea`): en el exterior, una por celda cargada.

## Zona exterior

En un exterior, GameWorld lleva 5x5 celdas alrededor del jugador (`here()`, `sameSpace()`). Las referencias persistentes
del mundo se sitúan por su posición. En las gafas, los cambios de celda de la partida se apuntan (`app.move`) y se hacen
entre sistemas. Las puertas con destino pasan por `GameWorld::useTeleportDoor`.
