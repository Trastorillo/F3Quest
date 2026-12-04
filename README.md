# F3Quest

Motor libre para jugar en VR, en Meta Quest 3 (standalone, OpenXR), con **tu propia copia de Fallout 3 para PC**.

- **Sin código propietario.** Todo el código es propio. Las únicas bibliotecas de terceros son el cargador OpenXR de
  Khronos (Apache 2.0, `third_party/openxr_loader_1.1.63`) y dos decodificadores de sonido de dominio público
  (`third_party/stb_vorbis` para OGG y `third_party/dr_mp3` para MP3). No se usa ningún SDK cerrado de Meta.
- **Sin nada del juego.** El APK no lleva ningún fichero de Fallout 3. Al abrirlo, pide la carpeta `Data` de tu copia
  con el selector de archivos de Android y lee de ahí el `.esm`, los modelos y las texturas.
- **Referencia.** La decompilación [f3_decomp](https://github.com/momusdigital/f3_decomp) sirve solo para consultar
  cómo funciona el juego (formatos, convenciones). No se copia código de ella: está reconstruida a partir del
  ejecutable original.

> **¿Vas a continuar el proyecto?** Empieza por [SIGUIENTE_PASO.md](SIGUIENTE_PASO.md).

## Estado (0.1.0)

- Lectores propios de BSA (v104), ESM (TES4), NIF (20.2.0.7 / BS 34) y DDS (DXT1/3/5), con descompresión zlib propia.
  Probados con los datos de la versión GOG 1.7.0.3:
  - los 26.000 ficheros de `Meshes`, `Textures` y `Misc` se descomprimen bien;
  - 718.952 registros del `Fallout3.esm` se leen sin errores;
  - 10.961 de 10.989 modelos se leen (los 28 restantes son ficheros viejos que el juego no pinta);
  - las 12.261 texturas se decodifican.
- VR: carga una celda interior (por defecto `Vault101d`) y la pinta a escala real con sus texturas, materiales,
  transparencias y la iluminación de la celda (ambiente, direccional y hasta 8 luces por objeto, por vértice).
- Controles: stick izquierdo para andar (hacia donde miras), stick derecho para girar (suave o por saltos de 45°).
- Colisiones con la geometría que se pinta: el suelo se sigue (escaleras y rampas de hasta ~40 cm por paso), las
  paredes frenan y se desliza a lo largo de ellas, y hay gravedad.
- Puertas: mira una puerta de cerca (vibra un poco el mando derecho) y pulsa el **gatillo derecho** o **A** para
  cruzarla. Se carga la celda del otro lado. Las puertas que llevan al exterior todavía no funcionan (vibración larga).

- Sonido (si está `Fallout - Sound.bsa`): el ambiente de cada celda (su espacio acústico), los emisores colocados
  y las actividades y luces que zumban, en 3D respecto a la cabeza (nivel y retardo entre oídos y sombra de la
  cabeza), los sonidos de las puertas y la música de la celda (los MP3 sueltos de `Data/Music`). Sale por AAudio.

Falta casi todo lo demás: exteriores, criaturas, scripts, diálogo (y sus voces), inventario, Pip-Boy, combate...

## Cómo se prepara en las gafas

1. Copia al Quest la carpeta `Data` de tu Fallout 3 (por cable, por ejemplo a `Download/Fallout3/Data`). Bastan
   `Fallout3.esm`, `Fallout - Meshes.bsa`, `Fallout - Textures.bsa` y `Fallout - Misc.bsa`. Para el sonido, añade
   `Fallout - Sound.bsa` y, para la música, la carpeta `Music`.
2. Abre F3Quest, pulsa **Elegir carpeta Data** y elige esa carpeta. También vale la carpeta del juego que la
   contiene.
3. Pulsa **Entrar en VR**.

Alternativa para pruebas: copiar esos ficheros a `Android/data/io.f3quest/files/Data`. Si están ahí, la app los usa
sin preguntar.

## Compilar

Hace falta el SDK de Android con el NDK 29.0.14206865, CMake 3.31.6, build-tools 36.0.0, la plataforma android-35,
un JDK y Python 3.

    python tools/build_apk.py            # deja el APK en dist/F3Quest.apk
    python tools/build_apk.py --install  # y lo instala por adb

Herramienta de PC para probar los lectores con tus datos (MSVC 2019, `tools/build_pc.cmd`):

    f3info checkbsa "<Data>/Fallout - Meshes.bsa"
    f3info nifcheck "<Data>/Fallout - Meshes.bsa"
    f3info esm      "<Data>/Fallout3.esm"
    f3info cells    "<Data>/Fallout3.esm" vault
    f3info cell     "<Data>" Vault101d
    f3info render   "<Data>" Vault101d vista.png   # vista previa por software desde el inicio
    f3info walk     "<Data>" Vault101d             # simula andar en 8 direcciones (colisiones)
    f3info doors    "<Data>" Vault101d             # puertas, destino y suelo al otro lado
    f3info soundcheck "<Data>/Fallout - Sound.bsa"  # decodifica todos los sonidos
    f3info sound    "<Data>" Vault101d [mezcla.wav] [segundos]  # qué suena en la celda (y una mezcla para oírla)
    f3info soundpan "<Data>" sound\fx\...\x.wav vuelta.wav    # un sonido dando vueltas a la cabeza (auriculares)

## Estructura

| Ruta | Contenido |
|---|---|
| `src/data/` | Lectores de formatos: `inflate`, `bsa`, `esm`, `nif`, `dds` |
| `src/world/` | Montaje de una celda a partir de las referencias del ESM, iluminación y colisiones |
| `src/audio/` | Sonido: decodificadores (WAV, OGG, MP3), mezclador con sonido 3D y lo que suena en cada celda |
| `android/` | Parte VR nativa (`main.cpp`), salida de sonido (`audio_android.cpp`), las actividades Java (selector de carpeta) y el manifiesto |
| `tools/` | `build_apk.py`, `build_pc.cmd` y la herramienta de PC `f3info` |
| `third_party/` | Cargador OpenXR de Khronos, stb_vorbis y dr_mp3 |

Fallout 3 es una marca de ZeniMax Media Inc. Este proyecto no está afiliado ni respaldado por Bethesda ni por
ZeniMax.
