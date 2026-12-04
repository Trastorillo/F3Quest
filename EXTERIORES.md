# Exteriores (Yermo Capital y demás espacios de mundo)

Estado: primera versión, compilada y probada con un ESM sintético, **sin probar todavía con los datos del juego ni
en las gafas**. Lo primero es pasar por `f3info` en el PC (abajo).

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
    hasta 4 (~290 m), solo el terreno. Se descarga con una celda de margen.
- `android/exterior_gl.*`: sube las celdas a la GPU poco a poco (2 texturas y 8 modelos por fotograma), comparte
  modelos y texturas entre celdas, pinta el terreno con su propio shader (base + 6 capas mezcladas por vértice),
  los objetos con luz de sol y niebla, y el agua como un plano. También las colisiones (las de la celda donde
  está el jugador, nunca por debajo del terreno) y las puertas.
- `android/main.cpp` solo llama a `ExteriorView`: al cruzar una puerta que da al exterior, al volver a un
  interior y al arrancar con una celda de inicio `@Mundo x y`.

## Probar en el PC

    f3info worlds    <Data>                         # mundos, celdas, límites, altura del agua
    f3info extdoors  <Data> Vault101d               # puertas al exterior y la celda (x, y) a la que llevan
    f3info exterior  <Data> Wasteland -3 -1 2       # monta 5x5 celdas: terreno, capas, refs, tiempos
    f3info extrender <Data> Wasteland -3 -1 yermo.png 0 200 -10   # vista previa (giro, altura extra, inclinación)
    f3info lod       <Data> Wasteland               # ficheros de LOD que hay en los BSA

Qué mirar: que `worlds` encuentre Wasteland con miles de celdas y terreno; que `exterior` no diga "terreno NO"
en celdas normales ni dé texturas que faltan; que la vista previa enseñe el suelo con relieve y los edificios
apoyados en él (la vista previa solo pinta la textura base de cada cuadrante, no las capas).

## Probar en las gafas

En la pantalla de inicio, como celda escribe `@Wasteland -3 -1` (mundo, x, y) para empezar directamente fuera.
También se puede salir por cualquier puerta que dé al exterior.

## Pendiente / por comprobar

- `kLandTextureTile` (cada cuántas unidades se repite la textura del suelo, ahora 512): ajustarlo a ojo en las
  gafas.
- Textura del suelo sin pintar: se prueban `landscape\dirtwasteland01.dds` y otras; `f3info exterior` dice cuál usa.
- Luz fija de mediodía (`exteriorDaylight`). Falta leer el clima (CLMT/WTHR) y la hora.
- LOD lejano: ni terreno ni objetos más allá de 4 celdas (la niebla lo tapa). `f3info lod` enseña qué ficheros
  hay para hacerlo después.
- Los personajes del exterior salen quietos (sin la piel en la GPU) y sin luces puntuales.
- Rendimiento en las Quest 3: medir con el registro (`ExteriorView::stats()`); si va justo, bajar
  `kTerrainRadius` o `kObjectRadius` en `exterior_gl.h`.
