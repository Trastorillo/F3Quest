# Tareas de F3Quest

> El tablero conserva el reparto histórico de diciembre. Para el estado de 2.6.2 y las pruebas pendientes, consulta [SIGUIENTE_PASO.md](SIGUIENTE_PASO.md).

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
| Comienzo completo y juego completo: rama de integración | Coordinador | `claude/inicio-completo` | Lleva dentro todo lo de abajo. 18 dic.: vídeos (introducción y saltos de tiempo) con FFmpeg; nombre del jugador con teclado, avisos de objetos, notas largas por páginas, sentarse y levantarse. 17 dic.: animaciones de los paquetes, guiones y frases, cámara del nacimiento, sentarse, fundidos, libro S.P.E.C.I.A.L. visible de bebé. `f3info partida --hasta MS16` acaba con hombre y con mujer. **Falta probarlo en las gafas**; si va bien, a `main` | `android/*`, `src/world/*`, `tools/*` |
| DLC: cargar los 5 ESM, sus BSA y sus funciones | partida-nueva | `claude/partida-nueva-f76925` | Hecho en el PC (25 dic., ver `MISIONES.md`) | `src/data/*`, carga en `android/main.cpp`, `tools/f3info.cpp` |
| Final del juego y misión principal entera (MQ01–MQ12) | juego-completo | `claude/juego-completo-2055d0` | En marcha (18 dic.) | `src/world/quest*`, guiones en `game_world.*`, `world_funcs.cpp`, `world_sim.cpp` |
| V.A.T.S., explosivos, miembros tullidos y desmembrar | combate | `claude/combate-f4b3ec` | En marcha (18 dic.) | `src/world/combat*`, `weapon*`, `player_body*`, `android/combat_vr.*` |
| Agua y nadar, pasos, reverberación, radios del mundo | exterior | `claude/exterior-016dce` | En marcha (18 dic.) | `src/world/exterior*`, `cell*`, `collision*`, `weather*`, `src/audio/*`, `android/audio_android.*` |
| Muerte y cargar partida, delitos y sigilo, Sandman y Caníbal | personaje | `claude/personaje-808f29` | En marcha (18 dic.) | `src/world/character*`, `inventory*`, `player_*`, `char_menus*`, `savegame*`, `android/pipboy.*` |
| Compañeros (Dogmeat, seguidores) y paquetes de IA | infancia | `claude/infancia-4d752e` | En marcha (18 dic.) | `src/world/actor*`, `navmesh*`, `world_sim.cpp`, fichero nuevo |

En `game_world.*`, `world_funcs.cpp` y `android/main.cpp` todos ponen solo enganches mínimos.

Ya fusionadas en esa rama (no seguir en ellas): `claude/cg01-48f73e`, `claude/exterior-016dce`, `claude/personaje-808f29`,
`claude/combate-f4b3ec`, `claude/caras-13c4cb`, `claude/juego-completo-2055d0`.

## Hecho y en `main`

- 22 dic. 2026 — Todo lo de `claude/caida-fisica` pasa a `main`, **sin probar aún en las gafas**:
  comienzo completo, combate, personaje, caras, sigilo, Pip-Boy, iluminación, menú de inicio y caída con física de los
  muertos. Las ramas ya fusionadas se han borrado; las que se nombran arriba son solo historia.
- 10 dic. 2026 — Reparto del comienzo completo en cuatro hilos (nota que estaba solo en `main`; ya terminado):

  | Tarea | Quién | Rama | Estado entonces | Ficheros |
  |---|---|---|---|---|
  | Comienzo completo hasta salir del Refugio: rama de integración (CG01 + exterior + lo de abajo) | Coordinador | `claude/inicio-completo` | Juntando ramas; prueba en las gafas al final | — |
  | CG02–CG04: cumpleaños, G.O.A.T., huida hasta salir del Refugio | Claude (hilo infancia) | `claude/infancia-*` | En curso | `src/world/game_world.*`, `src/script/*`, `src/world/quest.*`, `android/main.cpp`, `android/game_vr.*`, cabecera de enganches |
  | Personaje: SPECIAL, habilidades, inventario, libro S.P.E.C.I.A.L., habilidades destacadas, Pip-Boy | Claude (hilo personaje) | `claude/personaje-*` | En curso | `src/world/player_stats.*`, `src/world/inventory.*`, `android/pipboy.*` |
  | Combate: armas, daño, muerte, IA de combate | Claude (hilo combate) | `claude/combate-*` | En curso | `src/world/combat*.*`, parte del arma en `player_body.*`, rayos en `collision.*` |
  | Caras FaceGen y editor de cara (`ShowRaceMenu`) | Claude (hilo caras) | `claude/caras-*` | En curso | `src/world/facegen.*`, `android/race_menu.*`, `src/world/actor.*` |

- 9 dic. 2026 — Partida nueva jugable (CG00): mundo del juego, diálogo con voz y subtítulos, mensajes, NPC ocultos
  hasta que el guion los activa, recorte por frustum y foveación. Probada en las gafas. Entraron con ella el cuerpo
  del jugador y el salto (`claude/cuerpo-salto`), las texturas DXT de exteriores (`claude/project-thread-54t8p0`) y
  las fases 1 y 2 de los guiones (`claude/project-thread-udgvpe`).

## Descartado (solo como referencia)

- `claude/puertas-exterior-40aace`: hizo la partida nueva por duplicado. No se fusiona.

## Pendientes (sin asignar, por orden)

Repaso del 17 dic. 2026 con todos los hilos.

### Comienzo (hasta salir del Refugio)

2. **Caras**: sin movimiento de labios (`.lip`, `.tri`), parpadeo ni gestos; sin boca, dientes ni lengua.
3. **Pelo y piel**: no se usan `hat.egm` / `nohat.egm`, puede salir pelo doble, el tono del cuerpo no casa con el de la
   cara, Amata parece llevar bigote. Editor: sin barba, colores de pelo inventados, etiquetas en inglés.
5. **Bebé**: ni cuerpo ni manos, no gatea.
6. Postura en camas y en el suelo (las sillas, pupitres y taburetes ya se sientan y se levantan con su animación).
7. Desenfoque y tinte de los efectos de imagen (hechos solo los fundidos), sangre en la pantalla.
8. Guiones al coger objetos (la caja de juguetes de CG01).

En marcha (18 dic.): caras (labios, boca, pelo, editor) en el hilo de caras; armas y animaciones de los NPC en el
de combate; rendimiento y paisaje en el de exterior. Cada uno en su rama, sobre `claude/inicio-completo`.

### Combate

Hecho en la rama `claude/combate-f4b3ec` y probado en el PC (`f3info combate ... --animaciones`); el APK compila;
**falta verlo en las gafas**: arma de los NPC en la mano y en la funda, animaciones de sacar, guardar, disparar,
recargar, girar, paso lateral y atrás, cubrirse; caídas al morir (los muertos ya no se levantan); retroceso y gesto de
recarga del jugador; fogonazos e impactos con los modelos del juego; sangre visible; sonido del impacto según el material.

1. Material del impacto adivinado por los nombres del modelo y sus texturas (no hay física de Havok).
2. Sin sonidos de recarga (van en las marcas de texto de los .kf), sin
   apuntar arriba y abajo (aimup/aimdown), sin ataques fuertes ni de salto.
3. Las criaturas no tienen otras animaciones de muerte que las de su carpeta; la cucaracha cae con la de levantarse
   al revés. Cerca del jugador caen con física (`src/world/ragdoll.*`, `f3info caida`); lejos, con la animación.

### Efectos que aparecen al momento (23 dic. 2026, rama `claude/efectos-instantaneos`)

Hecho en el PC, **sin ver en las gafas**: fogonazo, humo, casquillo y trazadora en la boca del cañón (jugador y NPC), rayos
de láser y plasma, impactos según el material con su sonido y su marca, explosiones con luz, humo, tierra levantada y
quemadura, y sangre al herir y al cortar. `src/world/fx_burst.*` (puestos, luces breves y marcas), `src/world/combat_fx.cpp`
(qué sale en cada caso), `android/burst_gl.h` (subida y pintado). Prueba: `f3info disparos <Data> inventario|hoja|foto|coste`.

- Los nodos `AddOnNodeNN` de los nif llaman a un registro ADDN (número → modelo `MPS\*.NIF`): de ahí salen humo, polvo,
  trozos y gotas. Solo se usan en estos efectos; faltan en los objetos fijos de las celdas (fuegos, vapor) y sus sonidos.
- Valores nuestros, porque los datos no los traen: cuánto dura la luz de una explosión (`kBlastHold`, `kBlastFade`), lo que
  viven las marcas (40 s, 60 como mucho) y que una explosión a menos de 4,5 m se aclare (`kBlastSoften`, comodidad en VR).
- Las marcas usan el ancho de los datos para los dos lados (el alto es casi siempre el de fábrica del editor).
- Sin hacer: distorsión del aire (pide copiar la imagen a medio pintar), EFSH, viento de partículas (BSWindModifier).

### Fuera del Refugio (nada de esto probado en las gafas)

1. Exterior, bloque 4: hecho en el PC (subidas por tiempo, poses espaciadas, voces en otro hilo); falta medir en
   las gafas con la línea `exterior, ms de CPU` del registro.
2. V.A.T.S., explosiones. (Agua, pasos, reverberación y radios del mundo: hechos en el PC, ver EXTERIORES.md.)
3. `SetScale` en NPC, números dentro de los mensajes, listas REPL; el nivel de los NPC cuenta como si el jugador
   empezara en el 1.
4. Paisaje lejano en los mundos con otra rejilla (DCWorld09, DCWorld18, WashMonTop, ParadiseFalls): hecho en el
   PC, sin ver en las gafas.
5. Las 8 estaciones de metro sin suelo en la llegada: se aparece en el suelo más cercano hacia adelante (hecho
   en el PC; comprobar en las gafas que se entra andando).
6. Controles desactivados por un guion: fuera del Refugio no se bloquean (por si alguno no los devuelve).
7. Sonido: pasos y reverberación hechos en el PC (falta oírlos en las gafas).
8. Agarrar objetos sueltos: hecho en el PC (`src/world/loose.*`, `f3info juguetes`): los que traen masa en su NIF, con
   OnGrab y OnRelease. Falta: verlo en las gafas, que choquen entre sí y con los personajes, y el ruido al caer.

### Juego completo (repaso del 18 dic. 2026)

Guiones: de las 286 funciones que llaman los guiones del juego y de los 5 DLC (`f3info opall <esm>`), el motor
ya las conoce todas, también las de los DLC (repaso del 25 dic.). Pero algunas se conocen y no hacen
nada (lista `NOOP` en `src/world/world_funcs.cpp`); de ahí salen varios de estos huecos.

1. **DLC**: hechos en el PC los cinco, de principio a fin (tabla en `MISIONES.md`). Falta verlos en las gafas.
2. **Final del juego**: hecho en el PC (ver `JUEGO_COMPLETO.md`, «Final»). Falta: en las gafas, volver al menú en vez
   de cerrar la app; pintar `cellImageSpace` y `lodApocalypse`.
3. **V.A.T.S.**: no existe (en VR, una pausa con lista de partes del cuerpo y probabilidad).
4. **Explosivos**: granadas y minas (lanzar, detectar, desactivar), explosiones con daño en área, misiles, Fat Man.
5. **Cuerpos**: desmembramiento, miembros tullidos (el daño por parte del cuerpo ya existe), empujones
   (PushActorAway), montones de ceniza y de baba de las armas de energía.
6. **Compañeros**: Dogmeat y los seguidores contratables (seguir, esperar, órdenes, su inventario, karma).
7. **Delitos y sigilo**: robar, carterista, allanamiento, testigos, recompensas; ventajas Mister Sandman y Caníbal.
8. **Agua y nadar**: hecho en el PC (nadar, bucear, ahogarse, radiación del agua, beber del agua y de lavabos y
   fuentes; `f3info nadar`, `f3info sistemas`). Falta verlo en las gafas.
9. **Muerte del jugador**: pantalla de muerte y cargar la última partida; un menú de cargar partida.
10. **Sonido**: hecho en el PC: pasos según el suelo, reverberación de interiores, bajo el agua, radios del mundo,
   FadeSFX, pasos de los NPC (`f3info pasos`). Falta: sonidos de recarga, pasos de las criaturas.
11. Lo que ya está en «Comienzo», «Combate» y «Fuera del Refugio» de arriba.

Lo que sí está (ver `tools/f3sistemas.cpp`, prueba en el PC): inventario, efectos, medicinas, adicción, radiación,
niveles y ventajas, cerraduras, terminales, comercio, reparar, esperar, dormir, mapa, viaje rápido, radio del Pip-Boy,
guardar y cargar, clima y hora.
