# Juego completo: estado

Rama `claude/juego-completo-2055d0` (sale de `claude/inicio-completo`, 91a2557). Lo que el juego necesita al salir del
Refugio 101. Cada bloque se valida en el PC, se sube y se pasa al siguiente.

Comprobación de siempre: `f3info partida <Fallout3.esm> 2600 --hasta MS16` tiene que llegar a `SetStage CG04 200`
(segundo 1837 en la partida normal desde que los personajes andan por la malla).

| Bloque | Estado |
|---|---|
| 1. Guardar y cargar | Hecho en el PC; el APK compila; **falta probarlo en las gafas** |
| 2. Navegación (NAVM, A*) | Hecho en el PC; el APK compila; **falta probarlo en las gafas** |
| 3. Mundo de misiones fuera del Refugio | Hecho en el PC; el APK compila; **falta probarlo en las gafas** |
| 4. Sistemas del jugador | Hecho en el PC; el APK compila; **falta probarlo en las gafas** |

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

## 3. Mundo de misiones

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
- El piloto recorre la misión principal (MQ01, MQ03 a MQ06, MQ08, MQ09 y MQ11) desde la salida del Refugio hasta el
  final. MQ02 no la recorre. Última pasada (17-12-2026): `EndingBinks` en el segundo
  10624, con 2 puertas forzadas (`TRAMPA`: ChevyChasetoGNR01Ref y MQ05CisternDoorRef).

## Zona exterior

En un exterior, GameWorld lleva 5x5 celdas alrededor del jugador (`here()`, `sameSpace()`). Las referencias persistentes
del mundo se sitúan por su posición. En las gafas, los cambios de celda de la partida se apuntan (`app.move`) y se hacen
entre sistemas. Las puertas con destino pasan por `GameWorld::useTeleportDoor`.

## 4. Sistemas del jugador

- `src/world/effects.*` lee MGEF, SPEL, ENCH, ALCH, RADS y PERK. `character_effects.cpp` los aplica: medicinas, comida,
  adicción, radiación, ventajas, niveles, daño, armadura, desgaste, comercio y reparar.
- `src/world/world_player.cpp`: lo que el mundo da a los menús (`WorldServices`), radio, radiación del terreno, experiencia
  por muertes y retos de Conversación.
- `src/world/player_menus.cpp`: subir de nivel, ganzúa, terminales, comercio, reparar, esperar y dormir, mapa con viaje
  rápido, radio, ventajas, efectos, y qué hacer con un objeto.
- Combate (`CombatWorld`): la salud de todos es su valor de actor. `strike()` pasa cada golpe por `ActorHooks::hit`.
  Un guion dispara con `fireWeapon`; morir por radiación o veneno pasa por `playerDies`.
- Mandos en los menús: stick derecho mueve, A o gatillo derecho acepta, B vuelve, X cambia de pestaña, Y (sobre un objeto
  del Pip-Boy) abre usar, reparar o soltar. Agacharse cuenta como sigilo.
- Comprobar: `f3info sistemas <esm> <partida.sav>` (la partida, ya fuera del Refugio y con el personaje creado:
  `partida <esm> 1750 --hasta MS16 --guardar 1740 <f3q>`) y `f3info combate <Data> <celda> --personaje`.

## Lo que falta

- **Probar todo esto en las gafas.**
- Escribir el nombre del jugador (`GetPlayerName`), V.A.T.S. y puntos de acción, explosiones con onda, radiación del agua,
  radios colocadas en el mundo, reparar con objetos parecidos (listas REPL), `SetScale` sobre personajes.
- El argumento numérico de algunos mensajes (`ShowMessage` con `%.0f`, la bomba de Megaton) sale sin rellenar.
