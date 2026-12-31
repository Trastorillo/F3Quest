# Exteriores (Yermo Capital y demás espacios de mundo)

Estado: probado en las Quest 3 con los datos del juego (salida del Refugio 101, celdas -4,-4 a -1,-3) el 5/12/2026:
terreno, objetos, LOD, agua, cielo y colisiones correctos.

## Cómo funciona

- `src/world/exterior.*` (sin OpenGL, lo usan las gafas y `f3info`):
  - `Worldspace`: índice de un WRLD. Recorre el ESM una vez y guarda, por cada (x, y), su CELL, su LAND, sus
    referencias temporales y las persistentes del mundo que caen dentro (las persistentes van todas en una celda
    sin coordenadas; se reparten por su posición).
  - `buildTerrain`: decodifica el LAND. Alturas (VHGT, en pasos de 8 unidades y acumuladas), normales (VNML),
    color de vértice (VCLR), textura base por cuadrante (BTXT) y capas (ATXT + VTXT, opacidad en una rejilla de
    17x17 por cuadrante). Las texturas salen de LTEX -> TXST -> TX00. Caben 6 capas por cuadrante; si hay más,
    se quitan las que menos se ven.
  - `buildExteriorCell`: objetos, luces, puertas y personajes de la celda (con `addReferences()`, el mismo código
    que los interiores) y el terreno como modelo, para las colisiones y la vista previa.
  - `ExteriorStreamer`: hilo que carga las celdas alrededor del jugador. Hasta 2 celdas (~146 m) se carga todo;
    hasta 4 (~290 m), solo el terreno. Se descarga con una celda de margen. Más allá, el LOD lejano.
  - Mundos con terreno prestado: si el WRLD lleva el bit 0x01 en PNAM (Megatón, Paradise Falls, Oasis y la azotea de
    GNR), el suelo es el del mundo padre (WNAM), también en las celdas que el mundo no define, y la altura de agua por
    defecto es la del padre si no hay DNAM. Sus LAND propios son restos que no casan. `f3info extsuelo <Data> [mundo]`
    lo comprueba (celdas con objetos y sin suelo, escalones entre celdas) y dice qué referencias no se pintan.
  - LOD lejano (`selectLod`, `buildLodBlock`): bloques de `meshes\landscape\lod\<mundo>\` (terreno, niveles 4,
    8, 16 y 32 celdas, con su textura en `textures\landscape\lod\<mundo>\diffuse\`) elegidos como un árbol
    cuádruple que afina cerca del jugador, hasta 40 celdas (~2,3 km); y bloques de edificios de `...\blocks\`
    (nivel 4, más los `.high` encima) hasta 12 celdas (~700 m). Los vértices ya vienen en coordenadas del mundo. En las
    gafas, el LOD no se pinta dentro del rectángulo de celdas que ya está con detalle (se recorta en el shader).
    Cada mundo tiene su rejilla: en el Yermo los bloques empiezan en (0, 0), en otros no (DCWorld09: x4 y-14;
    DCWorld18: x3 y-19; ParadiseFalls: terreno de 4 en x-14 y edificios de 8 en x-11). Por eso no se calculan los
    nombres: `lodIndex` lee una vez por mundo los que hay en los BSA y saca el origen y el nivel de cada rejilla.
  - Árboles lejanos: van en los bloques de edificios (un bloque puede tener solo árboles). Se leen de
    `...\trees\<mundo>.level<L>.x<X>.y<Y>.dtl` (grupos por tipo; por árbol x, y, z, giro, escala, referencia; los
    nombres no siguen rejilla y alguno se solapa: se leen todos, se reparten por celda y se quitan los repetidos) y
    `...\trees\treetypes.lst` (ancho, alto y rectángulo de cada tipo en el atlas
    `textures\landscape\trees\treedeadlod.dds`; en los mundos `DLC4*`, `treeswamplod.dds`). Cada árbol son dos
    planos cruzados con recorte por alfa, a dos caras. Un tipo del Yermo trae el rectángulo estropeado y toma el
    de otro con las mismas medidas. `f3info lodcheck` los cuenta (~4000 alrededor de una celda) y
    `f3info ddspng <Data> <textura> <salida.png> [alfa]` vuelca el atlas.
  - Agua lejana: las formas sin textura de los bloques de terreno son su agua (`buildFarWater`), del tipo que dice el
    mundo (NAM3). Sus vértices ya vienen en coordenadas del mundo y el nodo les suma otra vez la esquina del bloque: se
    resta. Hasta la 3.5.1 se tiraban, y desde el Vertibird el río se cortaba a cuatro celdas, con el hueco y los faldones
    a la vista. `lodcheck` mira que cada una esté en su bloque y a la altura del agua de sus celdas. Desde lo alto
    (`waterHigh`) el agua cambia: un oleaje ancho que no se alisa, y sin el reflejo de las orillas, que es para mirar a
    ras de agua. `F3_LEJOS=1 f3info extrender ...` pinta las celdas y los bloques juntos.
  - Rendijas: el terreno de LOD lleva un faldón (una tira que cuelga del borde del bloque, 96 unidades por celda
    de lado) y el terreno de detalle otro de 384 unidades en el borde de cada celda; tapan las rendijas entre
    bloques de distinto nivel y entre el detalle y el LOD.
  - `.postapocalypse`: dos bloques de edificios junto a Megaton tienen otra versión para cuando Megaton ha
    volado. `setLodPostApocalypse(true)` la activa (empieza apagada; falta llamarlo cuando la bomba explote).
- `android/exterior_gl.*`: sube las celdas a la GPU poco a poco (2 ms por fotograma como mucho), comparte
  modelos y texturas entre celdas, pinta el terreno con su propio shader (base + 6 capas mezcladas por vértice),
  los objetos con luz de sol y niebla, y el agua como un plano. También las colisiones (los objetos de la celda donde
  está el jugador; el terreno solo como suelo, nunca como pared; si se intenta andar y no se avanza 1,5 s, se sube
  al jugador encima de lo que lo atasca) y las puertas. El alfa de los colores de vértice solo se usa si el shader
  del modelo lo pide (bit 0x8 de BSShaderPPLightingProperty).
- Personajes y criaturas: se montan como en los interiores (`addReferences`, `ActorBuilder`). Las formas con piel
  de los que tienen animación de reposo se suben con sus huesos y pesos (hasta 64 huesos) y se deforman en la GPU
  con el mismo shader de piel que los interiores. `ExteriorView::animate` calcula cada fotograma la pose de reposo
  en bucle (`rigWorld`, `skinPalette`) de los que están a menos de ~43 m; los más lejanos, uno de cada 8 fotogramas.
  `f3info exterior` cuenta personajes, animados y formas con piel (en las celdas probadas, todas caben).
- Luces puntuales (LIGH): las de cada objeto (las 8 más fuertes de su celda, como en los interiores) y, en el
  terreno, las 8 más fuertes de la celda; se suman a la luz del cielo ya pasada a lineal. En el Yermo hay muy pocas:
  14 referencias a LIGH en todo el mundo (bidones con fuego y hogueras), ninguna en Megaton; las farolas y
  ventanas brillan por su textura, no por una luz (`f3info clima <Data> <mundo>` las cuenta).
- Giros de las referencias: R = Rx·Ry·Rz con los ángulos negados (`refMatrix` en `cell.cpp`), comprobado con
  `f3info rotcheck` (las carreteras inclinadas quedan pegadas al terreno).
- Colisión en el exterior: paredes de la celda del jugador; suelo (con la gravedad) en esa celda, sus 8 vecinas y
  el terreno, con un escalón de ~80 cm sobre objetos. Las formas con mezcla y recorte chocan y se pintan como
  opacas recortadas; las transparentes se ordenan de lejos a cerca. El LOD de edificios se recorta celda a celda
  donde ya están los objetos.
- Memoria: si la GPU tiene S3TC sRGB (las Quest 3 sí), las texturas DXT se suben tal cual con sus mips (4 a 8
  veces menos que RGBA); si no, se descomprimen. El LOD de terreno usa texturas de 256 (512 los bloques de 4
  celdas). Cada ~11 s el registro dice los MB de texturas y la memoria del proceso.
- Texturas altas (1.4, `Settings > Display > Textures (restart)`, de fábrica Normal): las de los objetos de fuera llegan a 1024 en
  vez de a 512, y el filtrado de lado sube de 4x a 8x en todo. En la gráfica de las Quest 3, con tres lecturas por píxel a pantalla
  entera, de 0,85 a 1,19 ms por ojo; subir una DXT5 de 1024 tarda 1,4 ms (0,4 la de 512). `f3info efectos <Data> texturas
  <mundo> <x> <y>` calcula la memoria: unas 2,3 veces más alrededor de Megatón. Con 3 celdas en vez de 2 habría un 80 % más de
  triángulos, así que la distancia no se toca.
- `android/main.cpp` solo llama a `ExteriorView`: al cruzar una puerta que da al exterior, al volver a un
  interior y al arrancar con una celda de inicio `@Mundo x y`.
- Puertas (`useDoor` y `useExteriorDoor` en `main.cpp`): la XTEL de la puerta da la referencia del otro lado; si
  esa referencia cuelga de un WRLD (`EsmFile::worldOf`), el destino es el exterior. Se suelta la celda interior, se
  arranca `ExteriorView` en ese mundo y el jugador (la cabeza, no el centro de la zona de juego) aparece en la
  posición y el giro de la XTEL; espera quieto hasta que llega su celda y luego cae con la gravedad (la XTEL está
  a pocas unidades del suelo). Desde el exterior, una puerta con destino interior para `ExteriorView` y carga la
  celda como siempre. El índice del mundo se guarda al entrar: al volver a salir no se recorre otra vez el ESM.
- Clima y hora (`src/world/weather.*`, `SkySystem`): el WRLD da su clima (CNAM -> CLMT: horas de amanecer y
  atardecer, sol, tiempos posibles). Cada WTHR trae 10 colores para amanecer, día, atardecer y noche (cielo arriba,
  abajo, horizonte, niebla, ambiente, luz del sol, sol, estrellas), la niebla de día y de noche con su potencia, 4
  capas de nubes, sus sonidos y, por momento del día, un IMAD que ajusta la imagen (abajo).
  En el Yermo el clima solo trae `WastelandClear`: el tiempo lo eligen las regiones (XCLR de la celda -> REGN,
  datos de tipo 3, RDWT; la de más prioridad). Hay 14 (norte, este, ciudad, Megaton, oasis...): al pasar de una a
  otra cambia el tiempo con una transición de ~20 s. El reloj empieza en `GameHour` (12:00) y avanza con
  `TimeScale` (30: un día dura 48 minutos); se conserva al entrar y salir de interiores.
  - Luz: ambiente + sol·max(n·d, 0) sumados en gamma, como el juego, y pasados a lineal. El sol hace un arco del
    principio del amanecer (5:00) al final del atardecer (20:00) por el sur; de noche, la de la luna (el color "luz del
    sol" de la noche) en el arco que falta. Se apaga cerca del horizonte para que no haya saltos.
  - Niebla: `1 - ((lejos - d) / (lejos - cerca)) ^ potencia` (el juego pasa al shader lejos, lejos - cerca y la
    potencia): con potencia 0,4 apenas hay de cerca y se cierra al final.
  - Cielo: degradado (niebla en el horizonte, "cielo arriba" en lo alto, "cielo abajo" por debajo), estrellas
    (`skystars.dds`) de noche, el sol (`sun.dds` y `sunglare.dds` del clima) y las nubes: las formas de
    `meshes\sky\clouds.nif` (CloudDome, HorizonLayerClear, HorizonLayerOvercast, LowerLayer = DNAM, CNAM, ANAM,
    BNAM del WTHR) con la textura y el color de la capa, desplazándose con su velocidad.
  - Imagen: la base es el IMGS del mundo (INAM; el del padre si su PNAM tiene 0x20) y cada IMAD multiplica y suma
    (subregistros `11`-`14` y `51`-`54` en hexadecimal + `IAD`; vale su primera clave) saturación, luminancia media del
    contraste, contraste y brillo; el tinte es su TNAM. Se aplican como el shader del juego, después de la niebla y en
    gamma: saturación, tinte, brillo, contraste. Todo junto es «color·a + luminancia·rgb + algo fijo» (`packGrade`), así
    que en el shader cuesta una raíz, un producto escalar y tres sumas con producto por píxel. También lo llevan el cuerpo, las armas y las
    partículas. De noche no se resta el término fijo: el juego sube antes la imagen con su adaptación del ojo, que fuera
    no se hace, y sin ella lo oscuro se quedaría en negro.
  - Luna: el último byte del TNAM del clima dice si sale (0x80) y cuántos días dura cada fase (los 6 bits bajos: 3 en
    casi todos, 24 el ciclo; el Tranquility Lane no tiene). Ocho texturas (`sky\masser_*.dds`) según `GameDaysPassed`, y
    `moonshadow.dds` tapa las estrellas en su parte oscura. Gira 15 grados por hora: sale a las 18, arriba a medianoche,
    se pone a las 6. El tamaño (85), la inclinación (35 grados) y el fundido junto al horizonte (15 grados) son ajustes del motor
    que no vienen en los datos: sin comprobar contra el juego. La luz direccional de la noche sigue con su propio arco.
  - Cambios de tiempo: cada `1 + (255 - volatilidad)·22/255` horas de juego (23 con todos los climas del juego). Si un tiempo nombra una
    variable global, su probabilidad es lo que valga en la partida (Megatón y su bomba).
  - Lluvia: no hay. El motor tiene precipitación, pero sale del modelo del WTHR (MODL) y ninguno de los 45 lo trae.
    La nieve está solo en Anchorage, y son efectos colocados en el escenario (`dlcanch\effects\dlcanchsnow*.nif`), que ya
    se pintan como los demás (unas 2700 partículas vivas en el peor sitio probado).
  - Viento: arrastra solo las partículas con `BSWindModifier`, que en todo el juego y Anchorage son las de dos explosiones
    (`explosiongrenadefrag.nif` y `explosionnukacaps.nif`), y muy poco (3 %). Los demás humos y polvos llevan su propia
    dirección en el modelo.
  - Las fórmulas están en `weather.h` (`skyVertexLight`, `skyFog`, `skyGrade`, `skyColorAt`) y repetidas en los
    shaders de `exterior_gl.cpp`; la vista previa del PC usa las de `weather.h`.
- Sonido (`src/audio/soundscape.*`, `gatherExteriorSounds`): al cambiar de celda se monta lo que suena en ella:
  su espacio acústico y su música (XCAS, XCMO), sus emisores y los sonidos de sus regiones (XCLR -> REGN, bloque
  RDAT de tipo 7: RDSD, sonido + indicadores + probabilidad en millonésimas; RDMO, música). Los de la región suenan
  sueltos en un punto al azar a 5-20 m del oyente, más espaciados cuanto menor es su probabilidad. Sin música en
  la celda ni en la región suena `Music\Explore`. El ambiente y lo que ya suena no se cortan al cruzar de celda.
  Cada sonido suelto suena solo a sus horas (SNDD, bytes 10 y 11: fin e inicio en pasos de 24/256 h; los grillos,
  de 20:00 a 7:30) y, los de región, con su tiempo atmosférico (indicadores de RDSD: 1 agradable, 2 nublado, 4
  lluvioso, 8 nieve, frente a la clase del WTHR). El viento del WTHR (SNAM) suena en bucle. `ExteriorView` le pasa
  la hora y el tiempo al sonido (`f3a::sky`) cada segundo.

## Probar en el PC

    f3info worlds    <Data>                         # mundos, celdas, límites, altura del agua
    f3info extdoors  <Data> Vault101d               # puertas al exterior y la celda (x, y) a la que llevan
    f3info exttrip   <Data> Vault101a               # ida y vuelta: suelo al llegar, puerta de vuelta, suelo dentro
    f3info sound     <Data> @10C1 [mezcla.wav] [s]  # qué suena en una celda exterior (formID del CELL con @)
    f3info exterior  <Data> Wasteland -3 -1 2       # monta 5x5 celdas: terreno, capas, refs, tiempos
    f3info extrender <Data> Wasteland -3 -1 yermo.png 0 200 -10   # vista previa (giro, altura extra, inclinación)
    f3info extrender <Data> Wasteland -3 -1 yermo.png 90 400 -5 "6,13,18,22" [WTHR]   # con el cielo a esas horas
    f3info clima     <Data> Wasteland [regiones|cielo]  # clima, tiempos, colores, el cielo hora a hora
    f3info efectos   <Data> viento                  # el viento arrastra las partículas que le hacen caso
    f3info extinteriors <Data> Wasteland [rapido|celda] # puertas del mundo a interiores: se montan y hay suelo
    f3info lod       <Data> Wasteland               # ficheros de LOD que hay en los BSA
    f3info lodcheck  <Data> Wasteland -4 -4         # bloques de LOD que se eligen desde una celda
    f3info lodrender <Data> Wasteland -4 -4 lod.png 0 2000 -10   # vista previa solo con el LOD
    f3info extnear   <Data> Wasteland x y z [radio]  # objetos cerca de un punto (los de las líneas MARCA)
    f3info extground <Data> Wasteland x y z          # suelo de colisión en un punto (celda y vecinas)
    f3info rotcheck  <Data> Wasteland -4 -4 2        # convenciones de giro frente al terreno
    f3info nifinfo   <Data> meshes\...nif           # formas, propiedades, flags y alfa de un modelo
    f3info extperf   <Data> Wasteland -3 -1 2       # coste por celda en el hilo de pintar (empaquetar, poses, cielo)
    f3info voztiempo "<Data>\Fallout - Voices.bsa" 2000   # decodificar una voz frente a sacar su duración
    f3info nadar     <Data> Wasteland 7 -7           # orilla, nadar, bucear y volver a la orilla (agua del Potomac)
    f3info pasos     <Data> metal_solid 14 pasos.wav  # 8 pasos por un material con la acústica de un ASPC

Qué mirar: que `worlds` encuentre Wasteland con miles de celdas y terreno; que `exterior` no diga "terreno NO"
en celdas normales ni dé texturas que faltan; que la vista previa enseñe el suelo con relieve y los edificios
apoyados en él (la vista previa solo pinta la textura base de cada cuadrante, no las capas).

## Probar en las gafas

En la pantalla de inicio, como celda escribe `@Wasteland -3 -1` (mundo, x, y) para empezar directamente fuera.
También se puede salir por cualquier puerta que dé al exterior: la prueba de referencia es la salida del Refugio
101 (celda de inicio `Vault101a`, la puerta grande del túnel) al Yermo, y volver a entrar por la misma puerta.
`f3info exttrip <Data> Vault101a` da: llegada en Wasteland -4,-4 a 3 unidades sobre el suelo, puerta de vuelta
00018612 que lleva a Vault101a, 0 fallos. Entre el Refugio y la puerta de la cueva está la puerta con forma de
engranaje (00024710): se abre desde la plataforma con A y tarda 25 s.

Las puertas que se abren en el sitio, dentro y fuera, usan la animación de su modelo (`f3::DoorAnimator`,
src/world/door_anim.h; `ExteriorView::animate` en el exterior). Pendiente: las que llevan a otra celda cruzan
sin animarse, y los bloques de visibilidad de las animaciones (NiAlphaController, NiBlendBoolInterpolator) no se
leen.

Puntero de depuración: en el exterior, manteniendo pulsados los dos sticks 3 s se enciende (o apaga) un rayo rojo que sale del
mando derecho; el objeto al que apunta se resalta. Empieza apagado. Con el rayo apuntando al cielo (a nada), el
gatillo derecho adelanta el reloj 3 horas (el registro dice `cielo: ahora son las ...`), para ver la luz a otras horas.
Con el gatillo derecho se escribe en el registro una línea `MARCA n:` (esa pulsación no dispara ni activa nada) con la referencia, el objeto base, el modelo, la
forma tocada (textura, recorte, mezcla, espejo) y la posición. El mando vibra fuerte si ha señalado un objeto.

Marcas de Port Dev (`src/world/bug_marks.h`): con una clave en las gafas (`tools/clave_port_dev.py`; ni en el repositorio ni en el
APK), la pausa tiene la página `PORT DEV`. El modo empieza apagado en cada arranque; al encenderlo ahí (`DEV MODE`), el láser vale también dentro y cada marca se guarda en
`Android/data/io.f3quest/files/marks/<fecha>`: una línea en `marks.jsonl` (tipo de fallo, objeto, modelo, forma, textura, sitio,
versión y modo de imagen) y una foto sin el resalte. El rayo sigue la pose de los personajes y las puertas abiertas, y atraviesa los
haces de luz, que quedan apuntados en `through`. Con la clave, apuntar a nada también marca (un muro invisible, algo que falta); la
hora del cielo se adelanta en la página (`SkySystem::setShift`: solo el cielo, no el reloj de la partida) y vuelve a la suya al apagar el modo. No señala las armas en la mano ni al otro jugador. `f3info marcas <carpeta vacía>` lo prueba.

## Agua y sonido del jugador

- Agua: la altura y el tipo (WATR) salen de la celda (DATA 0x02, XCLW, XCWT) o del mundo (NAM2); las formas con
  `WaterShaderProperty` no chocan y cuentan como agua. Con el agua por encima de 92 unidades sobre los pies se
  nada (flota con los ojos fuera); mirando hacia abajo o arriba se bucea. Bajo el agua el aire dura 20 s y luego
  quita 10 de salud por segundo (el ESM no tiene GMST de esto: valores a ojo), salvo con WaterBreathing. Un agua
  con daño (FNAM 0x01) irradia mientras se está en ella: los rad del hechizo de beberla (XNAM) por
  `fSwimRadiationDamageMult`. IsSwimming, IsInDangerousWater, IsRaining (clase del WTHR 0x04), IsMoving e
  IsRunning (jugador y NPC) ya no son NOOP.
- Pasos: cada ~1 m (andando), con el material de lo que se pisa adivinado por la textura (el del juego está en
  la colisión de Havok, que no se lee) o, en el terreno, por la capa que más se ve; `sound\fx\fst\<material>`.
- Reverberación de los interiores con la acústica de la celda (ANAM del ASPC, lista de entornos de siempre:
  pasillo, cueva, alcantarilla...), solo para los sonidos con posición. Bajo el agua, todo apagado (paso bajo).
- Radios del mundo: los activadores con emisora (RNAM: radios antiguas, gramolas, altavoces) se encienden y apagan
  al activarlos (las `...STARTON` se encienden solas al cargar). Con el Pip-Boy apagado se oye la radio encendida
  más cercana (hasta ~17 m) desde donde está; también los personajes con SetNPCRadio.
- FadeSFX (el final, MQ11) apaga los efectos en esos segundos; vuelven al cambiar de celda.
- Beber: activar mirando hacia abajo con el agua al alcance, o un activador con agua (WNAM: lavabos, retretes,
  fuentes, bocas de riego; su sonido en VNAM). Se lanza el hechizo de beber del WATR (XNAM).
- Pasos de los NPC (personas, no criaturas) que andan a menos de ~20 m, con el material de lo que pisan.
- Imagen de los interiores (IMGS de la celda, XCIM, o de SetCellImageSpace): saturación, contraste, brillo y
  tinte en el shader de los interiores; brillo y contraste a la mitad y el tinte sin oscurecer, porque aquí no
  hay el HDR del juego (`f3info imagen <Data> <celda>`). Megatón destruida en el LOD (TriggerLODApocalypse):
  `f3info lodcheck <Data> Wasteland 8 -6 apocalipsis`.

## Pendiente / por comprobar

- `kLandTextureTile` (cada cuántas unidades se repite la textura del suelo, ahora 512): en la decompilación no se
  ha encontrado el valor; ajustarlo a ojo en las gafas.
- Textura del suelo sin pintar: la del juego es `Landscape\DirtWasteland01.dds` (`sDefaultLandDiffuseTexture`,
  confirmado en la decompilación), la que ya se usa.
- Clima (por comprobar en las gafas): brillo de día y de noche, el tamaño del sol, las nubes (de PC solo se ha
  visto la luz y el cielo sin nubes, con `extrender ... "6,13,18,22"`), la imagen de cada tiempo, y el tamaño y el
  camino de la luna. No se hace el HDR ni el resplandor (bloom) de los IMAD y los IMGS.
- Truenos y relámpagos: Fallout 3 no los tiene. Ninguno de los 45 WTHR (juego y cinco DLC) trae un sonido de tipo 3
  (trueno), y no hay ningún SOUN ni archivo de sonido con ese nombre. Los nublados urbanos llevan el color del
  relámpago en blanco (DATA 12-14), pero sin sonido ni modelo. Los retumbos lejanos son sonidos de región
  (`AMBRGenericRumble2D6` y otros) y ya suenan.
- Efectos (`world/fx.*`, `android/fx_gl.*`, `f3info efectos`): partículas, haces, brillos y piezas que se mueven solas.
  No se pintan los que lanza algo (106 modelos con el ritmo en una secuencia, y `meshes\mps`: impactos, humo de los
  disparos, sangre) ni la refracción. La mezcla en gamma se aproxima (`fxAlpha`).
  Las partículas y los nodos en modo 2 (`RIGID_FACE_CAMERA`: las nieblas del metro) van paralelos a la pantalla, como en
  el juego: dependen de hacia dónde se mira, no de dónde se está, y no giran al pasar a su lado. De más para VR: no se
  ladean con la cabeza y se desvanecen al atravesarlos. Los modos 1, 3, 4 y 5 sí miran a la posición (`f3info efectos
  <Data> orientacion`).
- Sonido: los emisores de las referencias persistentes del mundo (de la celda persistente, sin coordenadas) se
  suman a la celda en la que caen (`gatherExteriorSounds`). En el Yermo hay pocos (dos SOUN; `f3info clima` los
  lista). Solo suenan los de la celda del jugador, no los de las vecinas.
- Interiores desde el Yermo (`f3info extinteriors <Data> Wasteland`): 235 puertas a 185 interiores; 177 se montan
  con suelo donde se aparece; las otras 8 son estaciones de metro (FriendshipMetro02, FriendshipMetroUtility,
  MarigoldStation01, MetroCenter08, NorthwestSenecaMetro01, WarringtonStation02, zFairfaxMetro,
  zcArlingtonToWasteland) donde el punto de llegada, junto a la verja, no tiene suelo: en las estaciones que
  van bien, el pasillo `MetHallExitHigh01` está pegado a la verja; en estas, 520-610 unidades más allá y 128 más
  abajo, sin nada en medio. Así viene en el ESM, en las mallas y en la colisión de Havok (comprobado). Arreglo:
  `findLanding` (cell.*) pone al jugador en el suelo más cercano hacia adelante (56-280 unidades);
  `extinteriors` dice "arreglado" y ya da 0 fallos. Con `extinteriors <Data> Wasteland <celda>` saca, para una
  que falle, las piezas cercanas, sus formas y un mapa del suelo alrededor. Por comprobar en las gafas que
  desde ahí se entra andando en la estación.
- LOD (por comprobar en las gafas): los árboles lejanos (planos cruzados, no giran hacia la cámara), los
  faldones contra las rendijas. Al cargar una partida anterior a la explosión después de otra posterior, el LOD sigue destruido
  (GameView no tiene un aviso para deshacerlo).
- Personajes del exterior: solo la animación de reposo (no andan, no tienen IA). Las luces de una celda no
  alumbran a los objetos de la celda de al lado.
- Rendimiento en las Quest 3: medir con el registro (`ExteriorView::stats()`); si va justo, bajar
  `kTerrainRadius` o `kObjectRadius` en `exterior_gl.h`.
- Rendimiento (bloque 4, medido en el PC con `extperf`): montar una celda cuesta 12-290 ms, pero en el hilo
  de carga; en el hilo de pintar, empaquetar los vértices de una celda ≤0,7 ms, las poses de 32 personajes
  0,85 ms y el cielo casi nada. Hecho: subidas a la GPU por tiempo (2 ms por fotograma), poses cada fotograma
  hasta 43 m, cada 2 hasta 100 m y cada 8 más lejos, y voces decodificadas en otro hilo (antes, hasta 11 ms en el
  PC en el hilo del juego; en las gafas, los tirones de 15-30 ms al hablar). Cada ~11 s el registro dice
  `exterior, ms de CPU (media/máx.)` con update, subidas, animate y draw por ojo, y las llamadas de pintado:
  falta mirarlo en las gafas para ver si llega a 72 Hz y qué sobra. No es de este hilo: los tirones de 125 ms al
  montar el cuerpo del jugador y de 244 ms al volver a montar las caras.

## Vertibird que se pilota (prueba, hasta tres jugadores)

Settings > Flight > Vertibird (test). Fuera se posa uno en el llano más cercano. No es del juego original: usa su
casco (`vehicles\vertibird.nif`, el único con motores y hélices sueltos y sin girar) y la cabina de Broken Steel, que tiene el mismo ancho
en toda su longitud si se pone en (0, -200, 220). De la cabina se quita todo lo de delante de los pilotos por encima del salpicadero
(`openCockpit`), que solo dejaba una rendija, y se ponen unas costillas finas; los dos asientos suben `kRaise` y el salpicadero baja
`kDrop`. Atrás lleva objetos del juego (`kThings`) y tres luces (`kGlows`). `puesto` la pinta desde donde se diga.

- SpaceWarp a bordo (`SpaceWarp::ride`): lo que cae dentro de la caja de la cabina se mueve con el aparato, también los
  marcos finos que se escapan entre dos puntos de la imagen de movimiento, y la capa va sin avance. Para comparar en las gafas
  sin volver a instalar: `adb shell setprop debug.f3q.warp 1` (con avance), `2` (sin la caja), `3` (como en la 3.5.1), y `0`.
  Se lee al sentarse.
- `src/world/vertibird.*`: vuelo, frenado ante las paredes, sitios donde posarse y piezas. `android/vertibird_vr.h`: carga y pintado.
  `pilotVertibird` y `updateVertibird` (main.cpp): mandos, subir, bajar y sonido.
- Al avanzar baja el morro y en las curvas se ladea (`kNose`, `lean`), alrededor de la cabeza de los de delante. Se mueve la cabina,
  no la vista: el horizonte sigue recto, para no marear. Los invitados lo deducen de cómo se mueve; en los mensajes no va nada nuevo.
- Sin mandos, sentado, la mano no tiene sitio para bajar: pilotando (`HandGesturesInput::craft`) 4 cm ya bajan y 12 son a tope, y
  levantarla de las piernas a su altura no sube.
- Dentro no hacen daño al jugador y no se guarda hasta bajar.
- Se queda donde se deja (`ParkedVertibird`, `GameWorld::vertibird`): al salir de un interior, tras un viaje o al cargar, que va en la
  partida (sección VBRD; las versiones de antes se la saltan). Para traerlo al lado, se quita y se pone otra vez en Settings.
- Con amigos lo pone y lo pilota el anfitrión, y los invitados suben a su lado (`kVertibirdSeats`). Cada postura lleva detrás un
  paquete `kRide` con el sitio del aparato en ese momento; `seatFriend` sienta a cada uno en el de aquí, para que no tiemble a toda
  velocidad. Cada invitado se ve en el asiento de al lado del piloto, y al otro invitado, detrás. La idea viene de los mods de J3X
  (AGRADECIMIENTOS.md). Las versiones hasta la 3.4 no entienden `kRide` y siguen como antes. Lo prueba `red tres vertibird <Data>`.
- Entre los dos asientos de delante hay una pantalla con emisoras de internet, las del directorio de la página Radio Mundial de
  Trastorillo (radio-browser.info). Se señala con la mano o el mando derechos (`pointRadio`, main.cpp) y suena la misma para todos:
  `kRadio` lleva el número de la emisora en el directorio y cuántas se han elegido ya (gana la última), nunca una dirección. Cada
  gafa la busca y la pone por su cuenta, solo por https, con el reproductor de Android (`WorldRadio.java`, `android/world_radio.*`).
  Qué se ve y qué se elige, en `src/world/cabin_radio.*`; lo prueba `f3info vertibird <Data> radio`.
- La misma radio está en el Pip-Boy (DATA > Radio > World Radio, `CharacterMenus::inputAir` y `buildAir`), solo para el jugador. Hay
  un reproductor y dos dueños (`RadioLine`): a bordo manda lo que haya en la cabina, y si no, la del Pip-Boy. Con ella puesta callan
  las radios del mundo (`GameWorld::outsideRadio`); poner una del juego la apaga. No se guarda. Lo prueba `f3info pantallas`.
- La pantalla de novedades del menú inicial (`world/whats_new.h`) sale una vez por versión, con una foto del Vertibird hecha con los
  datos del jugador (`vertibirdPhoto`). En cada versión con algo que contar se cambian sus textos y se sube `kNews`. Lo prueba
  `f3info menus <Data> sesion`.
- `f3info vertibird <Data> vuelo` y `yermo <celda>...` lo prueban; `puesto` lo pinta.
