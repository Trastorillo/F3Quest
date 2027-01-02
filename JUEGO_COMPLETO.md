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
  final. MQ02 no la recorre. Última pasada (18-12-2026): el final llega en el segundo 9733, con 2 puertas forzadas
  (`TRAMPA`: ChevyChasetoGNR01Ref y MQ05CisternDoorRef). Los «ATASCO» que quedan son del piloto, no del juego: agota
  las charlas opcionales (Lucas Simms, Doctor Li, Elder Lyons) y la marcha de Liberty Prime (MQ11 30) dura unos 940 s.
- Cada misión por sus salidas: `f3info recorridos` y `tools/recorridos.txt`. Estado de todas en [MISIONES.md](MISIONES.md).
- `--boton <texto>`: el piloto elige el botón que lo contenga (para probar decisiones, como quién entra al Purificador).

## Final (MQ11 y EndingBinks)

- El panel del Purificador (`MQ11PPurityControlPanelScript`): el código 2-1-6 lo mete el jugador (EndDeath 1), Sarah
  si se le dice «You do it» (EndDeath 2), o nadie y se acaba el tiempo (EndDeath 3). El FEV de Eden en el panel
  auxiliar (MQA) pone EndEden 3.
- `EndingBinksScript` pide todos los vídeos en el mismo fotograma: `GameWorld::playVideo` los pone en cola y
  `ExitGame` espera a que acaben (`nextVideo`). Orden: B01 introducción, karma (B08 neutro; B17 y B02/B03/B04 alto;
  B18 y B05/B06/B07 bajo), muerte (B09/B10/B11), Eden (B12/B13/B14), cierre (B15 hombre, B16 mujer) y epílogo por sexo
  y raza (B19 a B26). `GetPCIsRace` mira la raza del editor de cara.
- En el PC: «FIN: el juego vuelve al menú» y la simulación para. En las gafas, `exitGame` cierra la app
  (`android/main.cpp`): volver al menú de inicio necesita allí un cambio pequeño.
- Con Broken Steel se sigue jugando después del final: hecho en el PC (`DLC03BS1`, ver `MISIONES.md`).
- Funciones nuevas: `SetCellImageSpace` (la vista la recibe en `GameView::cellImageSpace`), `IsImageSpaceActive`
  (efectos en marcha y su duración), `DisableNavMesh`/`EnableNavmesh` (los caminos no entran en esa malla) y
  `TriggerLODApocalypse` (`GameView::lodApocalypse`). Todo va en la partida (versión 6). `CompleteQuest` ya estaba.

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
- Dónde se señala un objetivo (`GameWorld::pointAt`), como en el original: la brújula y el mapa local, en la primera puerta del
  camino más corto (`doorRoute`: distancia andada, y las cerradas sin llave se rodean si se puede); el mapa grande, en el sitio
  mismo si está en la calle y, si está dentro, en la última puerta de la calle de ese camino. Los mundos de Washington encogen
  alrededor de su propio centro (`mapFit`) y el dibujo del mapa lleva un margen de 104 puntos de 1024 (`kMapMargin`).
  `f3info objetivos <Data> [celda o mundo]` lista los de todas las misiones y lo comprueba.
- Combate (`CombatWorld`): la salud de todos es su valor de actor. `strike()` pasa cada golpe por `ActorHooks::hit`.
  Un guion dispara con `fireWeapon`; morir por radiación o veneno pasa por `playerDies`.
- Y abre el Pip-Boy (al soltarlo) y B lo cierra; sin menú, B salta. Y mantenido enciende y apaga su luz: es la LIGH del
  juego (`PipboyLight640`), sale de la muñeca (`BurstFx::setLamp`) y hace que a uno lo vean mejor (`lightAt`).
- Las ventajas que no son un número del personaje las pregunta el combate con `ActorHooks::perkEntry` (`entry` en `effects.h`):
  probabilidad en V.A.T.S., Concentrated Fire, Paralyzing Palm, Mysterious Stranger, Grim Reaper's Sprint, minas, correr
  agachado y lo que dejan los muertos. Lo que suma Concentrated Fire por disparo (5 %) es nuestro: no está en los datos.
- Las ventajas que abren un menú (Intense Training, Tag!) se cogen con el de subir de nivel delante: el suyo espera en
  `heldHooks_` a que se cierre. `f3info ventajas <Data> --lista` dice qué hace cada ventaja y lo que falta por aplicar.
- Lo que se usa se busca por su punto de referencia (`mostCentered`) y, si no hay nada, por su cuerpo (`usableAhead`, OBND):
  en la bomba de Megatón, el relé de MQ02 o las teclas del purificador ese punto no se alcanza.
- Mandos en los menús: stick derecho mueve, A o gatillo derecho acepta, B vuelve, X cambia de pestaña, Y (sobre un objeto
  del Pip-Boy) abre usar, reparar o soltar. Agacharse cuenta como sigilo.
- Comprobar: `f3info ventajas <Data>`, `f3info alcance <Data> <mundo|celda> <referencia>...`, `f3info sistemas <esm> <partida.sav>` (la partida, ya fuera del Refugio y con el personaje creado:
  `partida <esm> 1750 --hasta MS16 --guardar 1740 <f3q>`) y `f3info combate <Data> <celda> --personaje`.

## Lo que se rompe, y las peleas grandes (0.9)

- Autobuses, coches, camiones, helicópteros y barriles pasan por las etapas de su `DEST` (`world/destruction.h`): fuego y
  humo, explosión, modelo calcinado y su guion. Lo que arde se sigue dañando solo hasta estallar, una explosión alcanza a
  los objetos de alrededor (en cadena, uno detrás de otro) y las piezas sueltas vuelan con un recorrido calculado al
  cargar: no hay física en ese momento. La partida guarda la salud del objeto, y la etapa sale de ella.
- Prueba: `f3info ia <Data> <mundo> <x> <y> --rompe EDID --golpe daño [--foto base]`; también guarda, carga y lo compara.
- En una pelea, el 80 % del tiempo se iba en mirar si cada enemigo ve a su blanco. Ahora `lineOfSight` para en lo primero
  que tapa, y cada uno mira unas diez veces por segundo (`seesTarget`): mismos tiros y aciertos, y 16 asaltantes pasan de
  0,48 a 0,16 ms por fotograma en el PC. Que los lejanos pensaran menos veces casi no ahorraba y les cambiaba el paso: no.
- **Settings > Gameplay > Extra Gestures** (encendido de fábrica; quitarlo ahorra algo de memoria; `masGestos`) añade los gestos del original
  que no son de hablar, comer o estar sentado: gente de pie, criaturas, robots apagados, golpes, amenazas y miedo. Salen del árbol
  IDLE de cada esqueleto (`world_manners.cpp`). Con él, el golpe solo se acusa en una parte ya tullida, como en el original;
  sin él, un tirón al azar como siempre. En las pruebas, `F3_GESTOS=0` lo quita.
- Con **Settings > Gameplay > Solid NPCs in Combat** encendido (de fábrica, desde la 2.6; se guarda como `bSolidCombat` y se aplica
  al momento), peleando no atraviesan el escenario: `CombatWorld::movePrecise` cuenta con el ancho y
  el alto del cuerpo, resbala por lo que toca y no cae por las rendijas del suelo. Si se atascan lo rodean y, si ni así,
  pasan a través de muebles, nunca de paredes ni puertas (`runPrecise`). Apagado, `moveActor` y `runTo` son los de siempre.
  Lo caro es buscar lo sólido que hay cerca, no la forma del cuerpo: cada personaje se lo guarda (`Combatant::close`) hasta que
  sale de esa zona o algo de la celda se abre, se mueve o desaparece (`CollisionWorld::version`).
  Prueba: `f3info ia <Data> <celda o mundo> <x> <y> --atraviesa N --enemigo "" --quieto [--sencillo | --alterna S] [--bandos]`. En cualquier otra orden de `f3info`, `F3_SOLIDOS=0` lo apaga.
- Al personaje que no se va a pintar se le calcula la postura uno de cada 8 fotogramas (2 si pelea). El margen es mayor que el
  de pintar, así que el que asoma ya la trae hecha. El registro dice cuántos se han posado.

## Partidas guardadas (1.3)

La lista de Load enseña la foto, el personaje, el nivel, la fecha y el tiempo jugado, en los huecos de `start_menu.xml`.
Con Y (Delete) se borra una, después de confirmarlo. En la pausa, igual, con la foto en el color de la pantalla. El nombre
y la foto van en las secciones `NAME` y `PICT`: el formato no cambia y una versión anterior se las salta. La foto sale del
ojo izquierdo (`android/save_picture.h`). Si no llega en segundo y medio, se guarda sin ella. Cuando una pregunta o una
conversación retiene el guardado, sale un aviso. Se comprueba con `f3info guardado foto <carpeta nueva>` y `f3info menus
<Data> sesion <salida>`.

## Pantalla y subtítulos (1.2)

`Settings > Display > Subtitle Height` mueve tanto las frases de diálogo como las ambientales.
`Original` conserva la posición anterior, `Low` es la nueva altura de fábrica y `Lower` baja un poco más.
Se aplica en la partida sin reiniciar. Se guarda como `alturaSubtitulos` y se recupera con los demás ajustes.
Los controles de visibilidad de los dos tipos de subtítulos siguen siendo independientes.

`Menu Position`, `Menu Size` y `Menu Distance` (2.1.4, `src/world/menu_place.h`) son para los menús que se abren delante: conversaciones,
mensajes, terminales, pausa, título, pantallas de carga, editor de cara y Pip-Boy en grande, además de los subtítulos y avisos. De fábrica
(`Follow Head`, `Normal`, `Medium`) todo queda como antes. Con `Fixed`, un menú se queda donde se abrió; solo vuelve a ponerse delante
al centrar la vista, o si se le da la espalda o se va uno a más de un metro durante segundo y medio. La brújula, el nombre de lo que se
mira y el indicador de sigilo siguen yendo con la vista, y la pantalla de V.A.T.S. tiene sus propios ajustes. Se comprueba con
`f3info ajustes <carpeta>`.

En `Settings > Display > Mode (restart)` se elige el perfil. Cierra y vuelve a abrir el juego para aplicarlo.
La aplicación elige el tipo de renderizado antes de compilar los shaders.

- **Performance** es el modo predeterminado y conserva la configuración probada de noche en Megatón en Quest 3. Pinta por separado cada ojo con
  MSAA 2x, SpaceWarp en partida y resolución dinámica. El shader de `android/eye_resolve.h` mezcla el color y conserva
  la profundidad más cercana para SpaceWarp.
- **Custom** conserva los ajustes manuales de SpaceWarp, Antialiasing y Dynamic Resolution.
  Mientras SpaceWarp genera fotogramas se suspende el MSAA en este perfil. La combinación con la resolución
  implícita de profundidad produjo imagen doble en movimiento en las Quest 3.

La resolución dinámica puede bajar al 70 % del ancho y el alto. Hasta la 1.2 no bajaba con SpaceWarp: las gafas ya
dan el periodo doblado y se volvía a doblar (`f3::frameBudget`; el registro dice los dos números). Con SpaceWarp la imagen va siempre entera: al 70 % se veía pixelado y doble, más hacia las esquinas. En la imagen de movimiento (4 veces más pequeña) las manos, el arma y los rótulos llevan el borde ensanchado: al andar, lo que no llegaba al centro de un punto se iba con el fondo (en una brújula de ensayo, el 67 % de las rayas). El registro indica los tiempos, el suavizado
y la resolución cada diez segundos. Los menús y el Pip-Boy suspenden SpaceWarp.
En multivista, cada programa de vértices usa `Stereo::vs()`, `TO_EYE` y, si necesita la posición del ojo,
`EYE_OF`. El bloque de uniformes 0 queda reservado. El descarte exige que ninguno de los dos ojos vea el objeto.

- **Performance 2** (1.3) es Performance con los dos ojos de una vez: multivista, MSAA 2x implícito
  y `android/multiview_depth.h`. Si las gafas no pueden, se queda en Performance.
- **Quality** (1.7, de prueba) es Performance 2 con el relieve y el brillo de las superficies (los mapas `_n.dds` del juego y las
  tangentes de sus modelos) y las texturas altas. La cuenta está en `src/world/relief.h` y, repetida, en `android/relief_gl.h`: si se
  cambia una, hay que cambiar la otra. Va por `#ifdef RELIEF`, así que los demás modos ni leen ni pintan nada de esto. Llega hasta
  50 m y no lo llevan el terreno ni lo lejano. En el PC se ve con `F3_RELIEVE=1` delante de `f3info render` o `extrender`, y
  `f3info relieve <Data>` comprueba los mapas y las tangentes. El brillo es uno por punto, no uno por luz como en el original.
- **Luz del Pip-Boy** (1.7.1): sale de la mano izquierda hacia donde apunta su mando, en haz (`src/world/spot.h`, repetido en
  `android/spot_gl.h`). En el original (`PipboyLight640`) alumbra en redondo, 768 unidades: se quedan su color y un resto de ese
  resplandor. Fuera, las demás luces van por vértice y ella por píxel. Para saber cuánto se le ve al jugador sigue contando la del
  juego. En el PC, `F3_LINTERNA=1` delante de `f3info render`.
- **Focos de las lámparas** (1.7.1, solo en Quality): dentro, cada haz que el juego pinta (`fxlightbeam*`) alumbra también
  el suelo, con su sitio, su abertura y su color. Cuatro o cinco mil haces en 380 celdas; los que dejan entrar la luz del cielo no
  llevan. No cuentan para la exposición. En el PC, `F3_FOCOS=1`; `f3info focos` los cuenta.
- **Focos de fuera** (1.7.2, solo en Quality, `exteriorSpots`): los haces que el juego enciende de noche (los de las regiones
  «InvertedDaylight»: en Megatón, todos), los resplandores de detrás de los letreros, las ventanas con luz y, a mano (`kSigns`), los
  letreros del saloon y de la clínica. Se apagan de día. Se suman en gamma por píxel, en objetos y terreno; cada celda los saca al
  cargarse. `F3_FOCOS=1 f3info extrender` los pinta y dice a cuántos les toca cada punto (en Megatón, 1-3). GPU a 90 Hz, de 22,2 ms:
  dentro de Megatón iba por 14-17 sin ellos; delante de la puerta, por 21-25: ahí solo hay cuatro.
- **Figuras de origami** (1.7.4): 26 escaneos del autor (CC BY 4.0), de adorno sobre mesas de interiores, de 20 a 30 cm. Van en el
  APK (`android/assets/origami.pak`): 6.000 triángulos y una textura de 512 cada una, aligeradas con `tools/origami/`. Los sitios están
  en `src/world/origami_spots.inc`. Fijas, sin referencia: ni se cogen ni salen en las partidas. Con una delante, A lee su nota
  (1.7.5): quién la diseñó (`src/world/origami_names.inc`) y quién la plegó.
- **Encontrar las figuras** (1.8, y el panda rojo también al volver al refugio, en `Vault101dMS16`: `againSpots()`, cuenta como el mismo): cada nota leída por primera vez cuenta (`GameWorld::foundOrigami`, sección `ORIG` de la partida, que
  las versiones anteriores se saltan). Cada tres dan un trofeo y un **Power Armor Repair Kit**, y con las 26 sale el último trofeo. El kit
  deja al 100 % la servoarmadura puesta, con su casco; no es del juego (`src/data/own_records.h`). De visita no cuentan. `f3info premio <Data>`. `f3info origami <Data> sitios <celda>`
  busca huecos en las mesas, y `comprueba`, que las puestas apoyan y no tocan nada.
- **Pistas de las figuras**: a Trastorillo se le pregunta "Can you give me a clue?" y dice dónde puede estar una de las que faltan; cada
  vez, otra. Van por zonas, empezando por Megaton (`kClues`, en `src/world/wanderer.cpp`). Sin misión en el Pip-Boy ni marca en el
  mapa. `f3info vagabundo <Data>`.
- **La ballena y el museo** (solo se descubre en cooperativo; no es del juego): cuando a los dos amigos les hace efecto el alcohol a la
  vez, habiendo estado a menos de 14 m, y salen al Yermo, a los 20 s cruza el cielo una ballena de origami de 200 m, una sola vez por
  partida. Dura 3 minutos y lleva una cifra pintada a brocha, distinta para cada uno (`src/world/whale.h`, sección `WHAL`;
  `android/assets/whale_numbers.r8` lo hace `tools/origami/cifras.py`). Con las dos cifras, Trastorillo marca en el mapa el museo, y
  entonces aparece su trampilla, bajo el tren parado al oeste de Shalebridge. A quien no la viera le da una adivinanza. La trampilla,
  las piedras y la galería son registros propios hechos con modelos del juego (`src/data/own_records.cpp`); las figuras, en
  `museumSpots()` (`src/world/origami.cpp`), y las notas leídas allí no cuentan como encontradas. `f3info ballena <Data>`; para verla
  en una captura del exterior, `F3_BALLENA=<segundo>,<cifra>`.
- **Refresh Rate** (1.7): 72 o 90 Hz, al momento y con cualquier modo (`android/display_rate.h`). A 90 se pide a la GPU un nivel alto; a 72,
  uno moderado (1.7.3), porque sin pedir nada las gafas ponen el alto. El moderado tiene techo (545 MHz; el alto, 599), así que a 72 se pide el alto mientras la
  gráfica pasa del 87 % de su tiempo y se vuelve al moderado tras 15 s por debajo del 65 % (`DisplayRate::follow`). El registro apunta cada 30 s el calor (`android/thermal.h`).
- Las luces que en el original parpadean o laten lo hacen en todos los modos (`src/world/light_flicker.h`).

Puntos claros en los contornos (visto en Springvale con Performance 2): el controlador partía el dibujo en dos al llenarse su
memoria de órdenes, y con MSAA implícito eso mezcla el objeto con el color de borrado. Lo llenaban los 192 vectores de huesos,
que se copiaban en cada pieza aunque no fuera un personaje. Ahora van en un búfer aparte (`android/bones_gl.h`): en la prueba se
partía desde unas 3500 piezas y ya no lo hace ni con 16000. No volver a meter bloques grandes entre los uniformes de lo que se
pinta muchas veces, ni consultas, `glFlush` o vallas a mitad del dibujo. El registro dice el máximo de piezas por ojo.

La primera versión de esto (la prueba 5) dio imagen doble en movimiento pese a pasar la prueba de profundidad. Esa prueba
pintaba una superficie lisa y no tenía bordes. Medido en las Quest 3: al copiar la profundidad se leía una sola muestra por
píxel, y en los bordes salía el color mezclado con la distancia del fondo, así que SpaceWarp lo movía mal. `gl_SampleID` no
sirve para separarlas: en multivista ese controlador devuelve basura. Ahora se pinta una vez por muestra con `glSampleMaski`,
cada una en su canal, y al leer se coge la más cercana, como en Performance (`f3::nearestDepth`). Esa copia se borra a cero:
con el color del cielo, que se suma a la distancia, el giro y sobre todo el HUD salían dobles. Un `glFlush` o un
`glFenceSync` a mitad del dibujo pierde la profundidad entera (medido); subir texturas o búferes, no. Probado en
las Quest 3 el 25-12-2026: ya no se ve doble. Delante de Megatón, frente a Performance: CPU de unos 16 a unos 11 ms y GPU de unos
18 a unos 21 ms, a 36 fotogramas en los dos. Sin medir en las zonas donde la CPU no llega. Después se pasó la copia
de RG32F a RG16F: en la prueba de carga baja de 2,0 a 1,1 ms (falta medirlo en el juego). El archivo
`sin_multivista` en `Android/data/io.f3quest/files` fuerza la compatibilidad por ojo sin MSAA.
En PC se comprueba con `f3info ojos x` y `f3info ajustes <carpeta vacía>`. En Quest se usan las pruebas EGL
`tools/f3depth_quest.cpp` y `tools/f3multiview_quest.cpp`. La primera espera 64 y 191 de profundidad; la segunda, de 64 a 72 y de 191 a 199. Las dos, 255 y 255
de color. La segunda mira además los puntos de un borde: ninguno sin la distancia de lo más cercano. También amplifica dos valores muy cercanos al plano lejano para comprobar la precisión.

Las sombras del sol (modo Quality, `world/sun_shadow.h` y `android/sun_gl.h`) se comprueban con `tools/f3sol_quest.cpp`, otra prueba EGL: pinta el

Fuera, en modo Quality, lo que está a más de 64 m se pinta con los programas sin relieve, focos ni sombras (`kPlain`, en `android/exterior_gl.h`): los datos por vértice de esos cuestan el doble. `F3_REPARTO=1 f3info extrender` dice cuántos triángulos caen a cada lado, y el registro de las gafas, cuántos se han pintado.

El andar por el exterior está en `src/world/exterior_walk`: una roca no se cruza por la cara que se ve, tampoco cayendo encima, y si se está dentro no frena, para poder salir. `f3info rocas` corre y salta contra las rocas del Yermo y dice cuántas veces se acaba dentro (`--antes`, con el andar viejo). Una rendija más estrecha que el cuerpo, con suelo a los dos lados, no deja caer, como en los interiores: el reborde que hay entre el puente de Rivet City y su plataforma dejaba al jugador parado.

Lo que un guion deja movido con `PlayGroup` (el puente giratorio de Rivet City) choca donde se pinta desde el primer momento, también al volver a la celda o cargar una partida: hasta la 2.1.5 la animación llegaba ya acabada y la colisión se quedaba en la pose guardada, así que el puente se veía puesto y se atravesaba. `f3info puente` lo pisa y anda su tablero de punta a punta por tres carriles y las juntas de sus extremos (`--antes`, como estaba; `--reciente`, viendo moverse el puente).

Fuera, el agua cuenta por honda que sea (2.1.5): hasta la 2.1.4 solo se buscaba a 400 unidades por encima de los pies, y quien caía al río desde la pasarela de Rivet City (1200 de hondo) dejaba de nadar y se quedaba andando por el fondo. `f3info aflote` tira al jugador al agua alrededor del portaaviones y mira que salga a flote y pueda irse; con `--fondo` empieza abajo, también bajo el casco, y con `--antes` busca el agua como antes.
mapa con la gráfica y lo compara con el del procesador. El 27-12-2026, 8 puntos distintos de 118272 como mucho; leerlo cuesta 0,6 ms por ojo a 1680x1760.
En PC salen en `f3info extrender` con `F3_RELIEVE=1` y horas; `F3_SIN_SOL=1` las quita, para comparar.

## Cristales, puertas grandes y acentos (2.8)

- Cristales: una luna que solo tiñe (`NifShape::pane`) multiplica lo de detrás en vez de sumarle un velo. En un modelo con varios vidrios, cada uno
  se ordena por su sitio (`alone`), y los trozos sueltos de una misma forma, entre ellos (`parts`, `android/glass_gl.h`). `f3info cristales <Data>`.
- Señalar una puerta: su centro, su pivote si lleva a otro sitio y, en las de más de 150 unidades de radio, cualquier punto de su superficie que se
  tenga delante (`Door::shape`, `aimedDoorIn`). `LPipeExtDoor01/02` llevan el tubo en diagonal y el pivote a 20 m: ni el centro, ni el pivote ni la caja
  sirven. Con un punto de la superficie gana la otra puerta si se la mira de frente.
- `f3info rejas <Data>` prueba las 4275 puertas desde donde el jugador se para andando; las que quedan son decorado o tramos de una misma escalera.
  `--todas i/n` abre y cruza las de interior; `--andando --todas i/n` va de puerta a puerta por el navmesh (sus avisos hay que mirarlos uno a uno).
- `RemoveAllItems` sobre el jugador no se lleva el Pip-Boy: los guiones que se lo quieren quitar lo hacen aparte (MQ04) y Anchorage no lo devuelve.
- Acentos: `f3info acentos <Data>`. Las letras propias (`text_canvas.cpp`) solo sabían las españolas.
- Servidor: sitio para una tercera persona (`/room/CODIGO/third`, `servidor/LEEME.md`). El juego todavía no lo usa.

## Margen para texturas de mods (medido el 30-12-2026, sin hacer)

`f3info texturas <Data> interiores i/n | <mundo> <x> <y> | archivos`, con los ajustes de Quality. Los topes de tamaño ya existen (1024 dentro; fuera,
512 o 1024). Peor caso, si todas fueran DXT5 de un mod: hoy se piden 32 MB en el interior mediano y 152 en el mayor; con tope 1024, 179 y 900; con
2048, 715 y 3600. Con el relieve a 512, bastante menos. Para hacerlo: tope 1024 y relieve 512, un presupuesto por escena que baje a 512 lo que no
quepa, y leer del archivo solo los niveles que se usan (una de 4096 son 21 MB de lectura para quedarse con 1,3). Las que no traen niveles se
saltan el tope (una de 4096 sin comprimir ocupa 85 MB y tarda medio segundo en el PC): hay que reducirlas al importar o rechazarlas.

## SpaceWarp (0.9, opcional)

En Performance está activo durante el juego. En Custom se puede elegir en Settings > Display. Se pinta uno de cada dos fotogramas y las gafas calculan el otro con la
profundidad y el movimiento de cada punto (`android/space_warp.*`). Lo quieto sale de la profundidad ya pintada; se
vuelve a dibujar, en pequeño, lo que se mueve por su cuenta: personajes, manos, armas, puertas y carteles del HUD. Se
apaga solo con un menú o el Pip-Boy delante y al seguir la bala, y se salta un fotograma en los teletransportes y los
giros a golpes. Mientras está puesto no hay foveación. Límites: el humo, el fuego y los cristales no llevan movimiento
propio y pueden temblar. La cuenta y los shaders están comprobados en el PC; cómo se ve y cuánto ahorra, sin probar en
las gafas.

## Lo que falta

- **Probar todo esto en las gafas.**
- Escribir el nombre del jugador (`GetPlayerName`), V.A.T.S. y puntos de acción, explosiones con onda, radiación del agua,
  radios colocadas en el mundo, reparar con objetos parecidos (listas REPL), `SetScale` sobre personajes.
