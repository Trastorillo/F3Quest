# F3Quest

Motor libre para jugar en VR, en Meta Quest 3 (standalone, OpenXR), con **tu propia copia de Fallout 3 para PC**.

- **Sin código propietario.** Todo el código es propio. Las únicas bibliotecas de terceros son el cargador OpenXR de
  Khronos (Apache 2.0, `third_party/openxr_loader_1.1.63`), dos decodificadores de sonido de dominio público
  (`third_party/stb_vorbis` para OGG y `third_party/dr_mp3` para MP3) y FFmpeg (LGPL, solo para los vídeos Bink). No se usa ningún SDK cerrado de Meta.
- **Sin nada del juego.** El APK no lleva ningún fichero de Fallout 3. Al abrirlo, pide la carpeta `Data` de tu copia
  con el selector de archivos de Android y lee de ahí el `.esm`, los modelos y las texturas.
- **Referencia.** La decompilación [f3_decomp](https://github.com/momusdigital/f3_decomp) sirve solo para consultar
  cómo funciona el juego (formatos, convenciones). No se copia código de ella: está reconstruida a partir del
  ejecutable original.

> **¿Vas a continuar el proyecto?** Empieza por [SIGUIENTE_PASO.md](SIGUIENTE_PASO.md).

## Estado (1.0)

- La misión principal y los cinco DLC llegan al final en las pruebas automáticas del PC, por 106 recorridos distintos. En las
  gafas solo se ha jugado una parte (ver [MISIONES.md](MISIONES.md)).
- Cooperativo para dos, en alfa: se pide ayuda desde la pausa y un amigo viaja a tu partida, en la misma wifi o por internet,
  con chat de voz opcional
  (ver [COOPERATIVO.md](COOPERATIVO.md)).
- **Conexión a internet.** Al abrirse, pregunta a GitHub si hay una versión nueva. Con el cooperativo por internet, además,
  usa un servidor de salas ([qué ve cada uno](servidor/LEEME.md)). No envía nada más.

Lo demás, por partes:

- Lectores propios de BSA (v104), ESM (TES4), NIF (20.2.0.7 / BS 34) y DDS (DXT1/3/5), con descompresión zlib propia.
  Probados con los datos de la versión GOG 1.7.0.3:
  - los 26.000 ficheros de `Meshes`, `Textures` y `Misc` se descomprimen bien;
  - 718.952 registros del `Fallout3.esm` se leen sin errores;
  - 10.961 de 10.989 modelos se leen (los 28 restantes son ficheros viejos que el juego no pinta);
  - las 12.261 texturas se decodifican.
- VR: carga una celda interior (por defecto `Vault101d`) y la pinta a escala real con sus texturas, materiales,
  transparencias y la iluminación de la celda (ambiente, direccional y hasta 8 luces por objeto), con
  la niebla lineal de la celda.
- Controles: los de Fallout 3 en consola, pasados a los mandos Touch (ver la tabla de abajo).
- Colisiones con la geometría que se pinta: el suelo se sigue (escaleras y rampas de hasta ~40 cm por paso), las
  paredes frenan y se desliza a lo largo de ellas, y hay gravedad.
- Puertas: mira una puerta de cerca (vibra un poco el mando derecho) y pulsa **A** (o, sin arma en la mano, el gatillo
  derecho) para cruzarla. Se carga la celda del otro lado, también si es el exterior (salida del Refugio 101 al Yermo y vuelta).
  Las que se abren en el sitio lo hacen con la animación de su modelo ("Open" / "Close": bisagras, engranajes,
  cierres, correderas) y dejan pasar al acabar de abrirse. La puerta grande del Refugio con forma de engranaje
  (un activador, que en el juego abre un script desde la consola del supervisor) se abre igual, mirándola desde la
  plataforma y pulsando A: tarda 25 s, como en el juego.
- Exteriores: terreno con sus capas, objetos, LOD lejano, agua, cielo y colisiones, cargados alrededor del jugador
  (ver [EXTERIORES.md](EXTERIORES.md)).
- Personajes: con su esqueleto, cuerpo, cabeza, ojos, pelo, ropa y Pip-Boy, sus horarios, conversaciones y combate.
- Sonido (si está `Fallout - Sound.bsa`): el ambiente de cada celda (su espacio acústico), los emisores colocados
  y las actividades y luces que zumban, en 3D respecto a la cabeza (nivel y retardo entre oídos y sombra de la
  cabeza), los sonidos de las puertas y la música de la celda (los MP3 sueltos de `Data/Music`). En el exterior, el
  viento, los grillos y demás sonidos de la región y la música de explorar. Sale por AAudio.

## Controles

Casi como Fallout 3 en consola (Xbox 360 / PS3; no salió en PS4): cada acción va al botón que ocupa el mismo sitio en
los mandos Touch, salvo B e Y, que están cambiados (saltar con la mano derecha es más cómodo). Lo que aún no existe en el port queda reservado.

| Mando Touch | Fallout 3 en consola | En F3Quest |
|---|---|---|
| Stick izquierdo | Moverse: a medias anda, a tope corre | Andar hacia donde miras, o correr si está encendido (stick derecho pulsado), más o menos deprisa según lo que se empuje. Con un mensaje de la partida o un menú delante, arriba y abajo eligen, y en el Pip-Boy a los lados cambia de página |
| Stick izquierdo pulsado | Agacharse (sigilo) | Agacharse y levantarse: la vista baja y se anda más despacio. Agacharse de verdad también agacha el cuerpo |
| Stick derecho | Cámara | Girar (suave o por saltos de 45°, según el ajuste del lanzador). En los mapas del Pip-Boy, los arrastra: sobre un sitio conocido, A viaja; en otro punto, pone el marcador |
| Stick derecho pulsado | Cambiar de cámara | Encender y apagar correr, con una vibración corta; se queda como está hasta volver a pulsarlo (al empezar o cargar partida, andando). También agachado; con demasiado peso no se corre |
| Los dos sticks pulsados 3 s | — | Encender y apagar el puntero láser de depuración (solo en el exterior; con el modo de Port Dev encendido, también dentro; con su clave y el modo apagado, no sale); ni agacha ni cambia correr |
| A | Activar | Abrir y cruzar puertas. Con un mensaje o un menú de la partida delante: aceptar la opción marcada |
| B | Pip-Boy | Saltar; sentado, levantarse (también con el stick izquierdo). Con un menú delante: volver o cerrarlo |
| X | Recargar | Recargar. Con el Pip-Boy abierto, ir al mapa del mundo; otra vez, al local |
| Botón de menú (izquierdo) | Pausa | Pausa; mantenido, el mapa del mundo |
| Y | Saltar | Abrir el Pip-Boy; mantenido, su luz. Con un menú delante: más opciones |
| Gatillo derecho | Disparar | Disparar o golpear con lo que lleva la mano derecha. Sin arma, apretado mientras se lanza la mano, un puñetazo; con un toque, habla, coge y abre, como A (hablar, si no hay pelea). Con un arma, solo habla con quien se tiene delante si no hay pelea: lo demás se activa con A. Con el puntero de depuración encendido solo marca: escribe el objeto señalado en el registro (`MARCA n:`), sin disparar ni activar. En el Pip-Boy y los menús, la pestaña siguiente |
| Gatillo izquierdo | Apuntar | V.A.T.S. (dentro, el derecho añade un disparo, A o el izquierdo ejecutan, y B quita el último o sale). Sin arma, apretado mientras se lanza la mano, un puñetazo; V.A.T.S., con un toque. En el Pip-Boy y los menús, la pestaña anterior |
| Agarre derecho | Agarrar (Z en el PC) | Coge lo que toca la mano o lo que se mira de cerca (juguetes, botes...); al abrir la mano se suelta o se lanza. También arrastra a los muertos. En la cadera o por encima del hombro guarda el arma que lleva la mano, o saca la que hay ahí |
| Agarre izquierdo | Granada | Coge lo que toca la mano, como el derecho. En el pecho saca un estimulante: se clava en el otro antebrazo o volviendo al pecho. En el cañón de un arma larga, la sujeta con las dos manos |

Las armas guardadas se ven en el cuerpo: dos en la cadera y dos a la espalda. Al elegir otra en el Pip-Boy, la de antes va a
su sitio, si está libre. Si en el sitio ya hay un arma, un toque del agarre la cambia por la de la mano; sin soltar el agarre algo
menos de un segundo, la que había pasa al inventario y la mano queda libre. En las armas con mira telescópica, al acercar el ojo a la lente se ve con el aumento que tiene en el juego. Todo esto
se quita y se pone en `Settings > Controls` (Body Holsters, Chest Stimpak, Two-Handed Aim, Scopes).

Las minas armadas pitan al acercarse: con A se desactivan y se guardan. Las que están puestas como un objeto más (en una mesa, en
una tienda) no saltan.

Los brazos del cuerpo siguen a los mandos; el Pip-Boy va en la muñeca izquierda (con `Settings > Display > Pip-Boy Screen` en
`Large`, se lee en grande delante del jugador). En `Settings > Display`, `Menu Position` en `Fixed` deja quietos los menús que se abren
delante en vez de seguir a la cabeza, y `Menu Size` y `Menu Distance` cambian su tamaño y su distancia. Con el Pip-Boy abierto, el grip
derecho agarra su pantalla para recolocarla (el stick derecho cambia su tamaño); si se suelta lejos de la muñeca, vuelve a su sitio. En el lanzador, "Postura: sentado"
sube la vista a la altura de pie (se mide al entrar y al recentrar la vista). Al moverse, las piernas andan y corren con las animaciones del juego (de pie o agachado, hacia donde se va).

## Qué falta

Por orden de interés (detalles en [SIGUIENTE_PASO.md](SIGUIENTE_PASO.md)):

1. Confirmar en las gafas la animación de reposo de los personajes y la colocación del pelo y del Pip-Boy.
2. Criaturas (ACRE / CREA): montadas, falta revisarlas en las gafas.
3. Caras con FaceGen. Ahora todos tienen la cara por defecto de la raza.
4. ~~Colisión con los personajes~~ (hecho).
5. Exteriores: hechos, con puertas de ida y vuelta y sonido. Faltan el clima, la hora del día y los árboles lejanos.
6. Menú del Pip-Boy, inventario.

Y todo lo que es juego en sí: scripts, diálogo, combate, IA...

## Cómo se prepara en las gafas

1. Copia al Quest la carpeta `Data` de tu Fallout 3 (por cable, por ejemplo a `Download/Fallout3/Data`). Bastan
   `Fallout3.esm`, `Fallout - Meshes.bsa`, `Fallout - Textures.bsa` y `Fallout - Misc.bsa`. Para el sonido, añade
   `Fallout - Sound.bsa` y, para la música, la carpeta `Music`.
2. Abre F3Quest, pulsa **Elegir carpeta Data** y elige esa carpeta. También vale la carpeta del juego que la
   contiene.
3. Pulsa **Entrar en VR**.

### Partidas del PC

Las partidas del Fallout 3 de PC (`.fos`, en `Documentos/My Games/Fallout3/Saves`) se pueden seguir en las gafas: cópialas a
`Download`, elige `Import` en el menú de inicio (o `Import PC saves` en la pantalla de la app) y marca una o varias. Salen en
`Continue` y `Load`, y el fichero original no se toca. Pasan el personaje, lo que lleva, las misiones, el mapa, los
contenedores, los muertos y los compañeros. No pasan los efectos de drogas a medias, lo que estuviera haciendo cada personaje ni
lo que añadan mods que no estén en las gafas.

Cada sesión deja su registro técnico en `Android/data/io.f3quest/files/registro_*.txt` (las 5 últimas, 2 MB como mucho cada
una): versión, celdas, fases de misión, partidas, errores, fotogramas por segundo y tiempos. De los diálogos
apunta quién habla y el número de la frase, no el texto. No lleva el nombre del personaje, y no se envía a ningún sitio.

Alternativa para pruebas: copiar esos ficheros a `Android/data/io.f3quest/files/Data`. Si están ahí, la app los usa
sin preguntar.

## Compilar

Hace falta el SDK de Android con el NDK 29.0.14206865, CMake 3.31.6, build-tools 36.0.0, la plataforma android-35,
un JDK y Python 3.

    python tools/build_apk.py            # deja el APK en dist/F3quest.apk
    python tools/build_apk.py --install  # y lo instala por adb

También se puede instalar a mano con `adb install -r dist/F3quest.apk`.

Herramienta de PC para probar los lectores con tus datos (MSVC 2019, `tools/build_pc.cmd`):

    f3info checkbsa "<Data>/Fallout - Meshes.bsa"
    f3info nifcheck "<Data>/Fallout - Meshes.bsa"
    f3info esm      "<Data>/Fallout3.esm"
    f3info cells    "<Data>/Fallout3.esm" vault
    f3info cell     "<Data>" Vault101d
    f3info render   "<Data>" Vault101d vista.png   # vista previa por software desde el inicio
    f3info walk     "<Data>" Vault101d             # simula andar en 8 direcciones (colisiones)
    f3info doors    "<Data>" Vault101d             # puertas, destino y suelo al otro lado
    f3info actors   "<Data>/Fallout3.esm" Vault101d  # personajes de la celda y su base
    f3info cell     "<Data>" Vault101d detalle     # incluye la prueba de piel en GPU
    f3info creatures "<Data>" [filtro]             # monta cada criatura (CREA) y resume los fallos
    f3info soundcheck "<Data>/Fallout - Sound.bsa"  # decodifica todos los sonidos
    f3info sound    "<Data>" Vault101d [mezcla.wav] [segundos]  # qué suena en la celda (y una mezcla para oírla)
    f3info exttrip  "<Data>" Vault101a             # ida y vuelta por las puertas al exterior (suelo y puerta de vuelta)
    f3info partida  "<Data>/Fallout3.esm" 120      # simula en seco la partida nueva (misiones y guiones, ver INICIO.md)
    f3info importa  "<Data>" [partida.fos]         # traer una partida del PC (sin fichero, una de prueba)
    f3info vmcheck  "<Data>/Fallout3.esm"          # ejecuta en seco todos los guiones del juego
    f3info doorinfo "<Data>" Vault101a             # modelo de cada puerta y las animaciones que trae
    f3info doorrender "<Data>" Vault101a 24710 0.5 v.png [-1]  # la puerta a medio abrir (fracción 0-1), vista de frente
    f3info sound    "<Data>" @10C1                 # qué suena en una celda exterior (formID con @)
    f3info soundpan "<Data>" sound\fx\...\x.wav vuelta.wav    # un sonido dando vueltas a la cabeza (auriculares)

## Estructura

| Ruta | Contenido |
|---|---|
| `src/data/` | Lectores de formatos: `inflate`, `bsa`, `esm`, `nif`, `dds` |
| `src/world/` | Montaje de una celda a partir de las referencias del ESM, iluminación, colisiones y personajes (`actor`) |
| `src/audio/` | Sonido: decodificadores (WAV, OGG, MP3), mezclador con sonido 3D y lo que suena en cada celda |
| `src/net/`, `servidor/` | Cooperativo: red entre gafas y servidor de salas |
| `android/` | Parte VR nativa (`main.cpp`), salida de sonido (`audio_android.cpp`), el menú de muñeca (`pipboy.cpp`), las actividades Java (selector de carpeta) y el manifiesto |
| `tools/` | `build_apk.py`, `build_pc.cmd` y la herramienta de PC `f3info` |
| `third_party/` | Cargador OpenXR de Khronos, stb_vorbis y dr_mp3 |

## Agradecimientos

A los proyectos que han hecho posible F3Quest (f3_decomp, FRIK, VRIK, Fallout: New Virtual Reality, OpenXR, stb_vorbis y dr_mp3): ver [AGRADECIMIENTOS.md](AGRADECIMIENTOS.md). Las notas de cada release los incluyen siempre ([plantilla](tools/NOTAS_RELEASE.md)).

Fallout 3 es una marca de ZeniMax Media Inc. Este proyecto no está afiliado ni respaldado por Bethesda ni por
ZeniMax.
