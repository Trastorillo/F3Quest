# Juego completo: estado

Rama `claude/juego-completo-2055d0` (sale de `claude/inicio-completo`, 91a2557). Lo que el juego necesita al salir del
Refugio 101. Cada bloque se valida en el PC, se sube y se pasa al siguiente.

Comprobación de siempre: `f3info partida <Fallout3.esm> 2600 --hasta MS16` tiene que llegar a `SetStage CG04 200`
(segundo 1837 en la partida normal desde que los personajes andan por la malla).

| Bloque | Estado |
|---|---|
| 1. Guardar y cargar | Hecho en el PC; el APK compila; **falta probarlo en las gafas** |
| 2. Navegación (NAVM, A*) | Hecho en el PC; el APK compila; **falta probarlo en las gafas** |
| 3. Mundo de misiones fuera del Refugio | **A medias**: en el PC la misión principal llega a MQ03 etapa 65; falta la parte de las gafas |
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

## 3. Mundo de misiones (a medias)

- `src/world/world_sim.cpp`: horarios (PSDT), personajes que van a su sitio sin que se les vea, pasear/patrullar,
  compañeros que cruzan puertas, celdas que se restablecen, coger objetos, contenedores, marcadores del mapa, y las
  funciones `fastTravel` y `passTime` (aún sin menú y sin probar).
- `src/world/world_funcs.cpp`: tabla con el resto de funciones de guion. Varias son vacías a propósito (final de la
  tabla: delitos, `GetHitLocation`, `GetAttacked`...): no salen en "aún sin hacer", pero tampoco hacen nada.
- `src/world/leveled.*`: cada referencia tiene su entrada de las listas por nivel, y se guarda.
- Objetos con guion que lleva alguien (OnAdd, OnEquip...) y holocintas de voz (Pip-Boy, NOTAS).
- Piloto (`tools/f3piloto.*`): `partida <esm> 9000 --hasta NADA --cargar <f3q> --mision MQ01,MQ02,MQ03 --atasco 250`.
  La partida de salida se hace con `partida <esm> 1580 --hasta MS16 --guardar 1575 <f3q>`. `--saltar` fuerza etapas.
  El piloto no pelea de verdad (los enemigos caen solos), atraviesa paredes y se quita cerraduras si no puede pasar.
- Medido sin forzar etapas: Megaton, Moriarty, GNR, Three Dog, Rivet City, Li, Jefferson Memorial, garaje de Smith
  Casey. MQ01 entera y MQ03 hasta la 65. MQ02 no se ha recorrido.

**Siguiente paso**: MQ03 65 ("Put on a Vault 112 suit"). `VaultSuit112Script` (0004B1D0) pone la 70; mirar qué bloque
usa y que el piloto se ponga el traje (`equipItem`), porque ahora no se pone nada. Después MQ04 en adelante.

**Falta en las gafas**: pintar lo creado con PlaceAtMe y los que llegan de otra celda; A sobre objetos, contenedores y
cadáveres; animaciones PlayGroup. Comercio, reparar, cerraduras y pirateo enseñan un aviso provisional o nada. Las
partidas guardadas a mitad de este bloque (versión 2) pueden no cargar.

## Zona exterior

En un exterior, GameWorld lleva 5x5 celdas alrededor del jugador (`here()`, `sameSpace()`). Las referencias persistentes
del mundo se sitúan por su posición. En las gafas, los cambios de celda de la partida se apuntan (`app.move`) y se hacen
entre sistemas. Las puertas con destino pasan por `GameWorld::useTeleportDoor`.

## Pausa del 17-12-2026: bloque 4 a medias

Hecho en el PC (compila; CG04 llega a la etapa 200 en las 3 partidas de regresión, 28 guardados y cargas sin fallos):
- `src/world/effects.*` (lee MGEF, SPEL, ENCH, ALCH, RADS, PERK) y `character_effects.cpp` (efectos, adicción, radiación,
  ventajas, niveles, cuentas de daño y armadura, desgaste, comercio, reparar).
- `src/world/world_player.cpp` (lo que el mundo da a los menús, radio, radiación, experiencia, retos de Conversación).
- `src/world/player_menus.cpp` (subir de nivel, ganzúa, terminales, comercio, reparar, esperar, mapa, radio, objeto).
- `f3info sistemas <esm> <partida.sav>` lo prueba todo sobre una partida guardada ya fuera del Refugio.

Falta:
1. `f3info sistemas` da 4 MAL: la abstinencia de Buffout no baja la Fuerza, y el Pip-Boy no se abre en la prueba (los
   otros dos, esperar, dependen de él). Sin investigar.
2. Gafas, nada hecho: `combat.cpp` tiene que usar `hit`, `weaponSpread` y `weaponFired`, igualar la salud de los personajes
   con la de CharacterSystem, e implementar `fireWeapon` y `playerDies`; `game_vr` `radio` y `radioStop`; `pipboy.cpp` el
   botón Y (`MenuInput::Alt`; que no salte con un menú abierto), las pestañas que no caben y pintar `MenuScreen::map`.
3. Repetir la misión principal entera en el PC, compilar el APK y poner al día este documento y TAREAS.md.
