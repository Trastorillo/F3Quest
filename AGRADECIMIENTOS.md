# Agradecimientos

F3Quest no existiría sin el trabajo de estos proyectos.

## Juego

- **Fallout 3**, de Bethesda Game Studios. F3Quest no incluye nada del juego: hace falta tener una copia legal y
  elegir su carpeta Data. Este proyecto no está afiliado a Bethesda ni a ZeniMax.

## Referencias

- [f3_decomp](https://github.com/momusdigital/f3_decomp): la decompilación de Fallout 3, consultada para entender
  cómo funciona el original. No se copia código de ella.
- [FRIK](https://www.nexusmods.com/fallout4/mods/53464) (Fallout 4 VR): cuerpo completo con IK y dedos movidos con
  los botones táctiles del mando. La idea de nuestro cuerpo y nuestros dedos viene de ahí.
- [VRIK](https://www.nexusmods.com/skyrimspecialedition/mods/23416) (Skyrim VR): el cuerpo con IK y los gestos de la
  mano que inspiraron a FRIK.
- [Fallout: New Virtual Reality](https://www.nexusmods.com/newvegas/mods/91589) (New Vegas): por enseñar cómo se
  juega un Fallout de esta época en VR.
- [FNVVRMC](https://www.nexusmods.com/newvegas/mods/100085) (New Vegas): la idea de llevar las armas
  en el cuerpo, el estimulante en el pecho, sujetar el arma con las dos manos y las miras. No se copia código de él.
- [xEdit](https://github.com/TES5Edit/TES5Edit): su documentación del formato de las partidas de PC, con la que se importan.
  No se copia código de él.
- [FO3WithMe](https://github.com/Marcm2003/FO3WithMe): cooperativo para el Fallout 3 de PC. Solo ideas de diseño para el
  nuestro. No se copia código de él.
- [Pilotable Vertibird](https://www.nexusmods.com/fallout3/mods/13955), de **J3X**, y
  [J3X Vertibird Plus](https://www.nexusmods.com/fallout3/mods/21874), la versión que lo continúa: la idea de pilotar un
  Vertibird por el Yermo. El nuestro está hecho de cero, sin armas, y no lleva archivos ni código de esos mods.
- [radio-browser.info](https://www.radio-browser.info): el directorio libre de emisoras de internet de la radio del Vertibird, el
  mismo que usa [Radio Mundial](https://trastorillo.github.io/RadioMundial/), de Trastorillo.
- [Strikers-Quest-MR](https://github.com/LanceSweatpants/Strikers-Quest-MR): el ejemplo de salas por internet que se miró
  para plantear las nuestras. No se copia código de él.

## Figuras de origami

- Los diseñadores de las figuras de origami: Jacky Chan (bulldog), Roman Diaz (zorro, gorrión, vaca, calavera de vaca, caballito de mar y unicornio), Han Ji Woo (arpía), Gen Hagiwara (violín), Eric Joisel (ratón), Shun Kato (barco), Kyohei Katsuta (boda de zorros, novia, novio y panda rojo), Ronald Koh (conejo), Robert Lang (búho, cuco y reloj de cuco), Meng Weining (dragón), Chuya Miyamoto (la Muerte), Wonseon Seo (pez mariposa y ballena) y Hojyo Takashi (buda y violinista). Falta por identificar al del grifo: si lo sabes, cuéntalo en *Issues*. Plegado y escaneos de [Trastorillo](https://sketchfab.com/trastorillo), con licencia [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).

## Quienes ayudan

- **MeWhenINameMyself**, por su ayuda y sus ánimos.
- **Fran Medina**, por los ánimos y las imágenes de los iconos.
- **ItzJustGhostie**, por su ayuda probando el juego.

## Bibliotecas incluidas

- [OpenXR SDK](https://github.com/KhronosGroup/OpenXR-SDK) de Khronos Group: el cargador de OpenXR (Apache 2.0).
- [stb_vorbis](https://github.com/nothings/stb) de Sean Barrett: decodificación de OGG (dominio público / MIT).
- [dr_mp3](https://github.com/mackron/dr_libs) de David Reid: decodificación de MP3 (dominio público / MIT-0).
- [FFmpeg](https://ffmpeg.org) 7.1.1: solo el lector de vídeos Bink, sin modificar, como bibliotecas compartidas
  (LGPL 2.1 o posterior). Código fuente y cómo compilarlas: `third_party/ffmpeg_7.1.1_bink/LEEME.md`.
