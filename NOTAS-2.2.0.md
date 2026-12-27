*Español primero. **English version below.***

# Español

**F3Quest 2.2.0** es un motor libre que corre en las propias Quest 3, sin PC. Sigue en desarrollo: se puede jugar, pero quedan cosas por hacer (mira *Fallos conocidos*).

**Hace falta tu propia copia de Fallout 3 para PC.** El APK no lleva ningún archivo del juego. Se ha probado con la versión GOG 1.7.0.3 en inglés: las voces, los diálogos y los subtítulos salen en el idioma de tu copia. Los menús del motor están en inglés.

> **Partidas:** las de versiones anteriores se abren en esta, pero **las que guardes con esta pueden no abrirse en las anteriores**. No quites de `Data` un DLC con el que ya hayas guardado. Por si acaso, guarda en un hueco nuevo y conserva las anteriores.

## Instrucciones de uso

### 1. Instalar el APK
1. Activa el modo de desarrollador de las Quest en la app Meta Horizon del móvil.
2. Conecta las gafas al PC por USB y acepta el aviso de depuración que sale dentro de ellas.
3. Descarga `F3quest.apk` (abajo, en *Assets*) e instálalo con SideQuest o con `adb install -r F3quest.apk`.

**Si ya tienes una versión anterior:** instala esta encima. Lleva la misma firma, así que se actualiza sin desinstalar. **No desinstales la app: se borrarían tus partidas.**

### 2. Copiar los archivos de tu juego
En el PC, abre la carpeta de Fallout 3 y busca `Data`. En las gafas, crea una carpeta, por ejemplo `Download/Fallout3/Data`, y copia dentro, sin cambiar los nombres:

| Archivo o carpeta | Para qué |
|---|---|
| `Fallout3.esm` | **Obligatorio** |
| `Fallout - Meshes.bsa` | **Obligatorio** |
| `Fallout - Textures.bsa` | **Obligatorio** |
| `Fallout - Misc.bsa` | **Obligatorio** |
| `Fallout - Sound.bsa` | Efectos de sonido |
| `Fallout - Voices.bsa`, `Fallout - MenuVoices.bsa` | Voces |
| carpeta `Music` | Música |
| carpeta `Video` | Vídeo de introducción |
| `Anchorage`, `ThePitt`, `BrokenSteel`, `PointLookout`, `Zeta` (`.esm`, `- Main.bsa` y `- Sounds.bsa`) | DLC, si los tienes |

Lo más fácil es copiar la carpeta `Data` entera.

### 3. Primer arranque
1. Abre **F3Quest** en las gafas (en la biblioteca, filtro *Orígenes desconocidos*).
2. Pulsa **Choose the Data folder**, entra en la carpeta que has copiado y acepta el permiso. También vale la carpeta que contiene a `Data`.
3. Debe poner **Data ready**. Si falta algún archivo obligatorio, dice cuál.
4. Si quieres, cambia el giro (**Turning**: suave o a saltos de 45°) y la postura (**Posture**). Siempre empieza en **Seated** (sentado), que sube la vista a la altura de alguien de pie.
5. Pulsa **Play**. En la pantalla de título, elige **New**.

Las siguientes veces va directo a la pantalla de título. Para volver a esta ventana y cambiar de carpeta, elige allí **Settings > Data**.

### 4. Guardar y cargar
El botón de menú del mando izquierdo abre la pausa: seguir, guardar, cargar, ajustes y cambiar entre sentado y de pie. También se guarda solo al cambiar de zona.

Cada partida de la lista enseña su foto y los datos del personaje. Con **Y** se borra la elegida, después de confirmarlo. Las partidas guardadas con versiones anteriores no tienen foto.

**Traer una partida del PC (en pruebas).** Copia tus `.fos` (en el PC suelen estar en `Documentos/My Games/Fallout3/Saves`) a `Download` en las gafas. En la pantalla de título elige **Import** y marca uno o varios archivos. Salen en **Continue** y en **Load**; el archivo original no se toca.

### 5. Ajustes
**Settings** se abre desde la pantalla de título o desde la pausa: dificultad, guardado automático, modo de imagen, 72 o 90 Hz, brillo, colores, subtítulos, posición, tamaño y distancia de los menús, texturas, volúmenes, giro, postura, punto láser, tamaño del Pip-Boy, gestos con las manos y V.A.T.S. El stick elige y cambia, A entra, B vuelve e Y restablece los valores de fábrica.

### 6. Actualizar desde las gafas
Desde la 0.5, **Settings > Update**, en la pantalla de título, busca la última versión en GitHub y la instala encima, sin PC y sin borrar partidas ni ajustes. La primera vez, las gafas te piden permiso para que F3Quest instale sus actualizaciones. Al terminar se cierra: vuelve a abrirlo desde la biblioteca.

Desde la 1.0, el menú de inicio avisa cuando hay una versión nueva y te pregunta si quieres instalarla.

Si vienes de la beta.3 o anterior, hay que instalarla a mano, porque aquellas no tienen el botón.

### 7. Jugar con un amigo (alfa)
Un amigo puede viajar a tu partida para ayudarte. Al viajar elige con quién va: con el personaje de su partida, que vuelve a ella con lo que gane, o con un viajero que solo se usa en el online y crece de visita en visita. Los dos necesitáis la 1.0 o posterior, vuestra propia copia del juego y los mismos DLC.
1. **Quien pide ayuda:** pausa > **SEND HELP BEACON**. Con conexión a internet, sale un código de amigo.
2. **Quien acude:** en la misma wifi, pausa > **DETECT LOCAL FRIENDS** (antes, DETECT FRIEND BEACONS); desde otra casa, pausa > **ENTER FRIEND CODE**.
3. **Para viajar:** la baliza sale en el Pip-Boy de quien acude. Pulsa **Y** > **World Map** > la baliza > **Travel**, dos veces, y elige con qué personaje vas. No puede haber enemigos cerca.
4. Para acabar: pausa > **BACK TO MY OWN BUSINESS**.

También hay balizas públicas (**SEND PUBLIC BEACON**). Para acudir a una: pausa > **PUBLIC BEACONS**, elige a alguien, di con qué personaje vas y viajas directamente a su partida. Cualquiera ve el nombre de tu personaje, su nivel y dónde está, y puede acudir. Al jugar por internet, el otro jugador puede ver tu dirección IP. Es para dos jugadores. Las opciones que usan internet llevan una señal de wifi.

**Encontraros:** mientras jugáis juntos, cada uno ve al otro en su brújula, marcado con una antena, y con su nombre en los mapas del Pip-Boy.

**Hablar mientras jugáis:** con el amigo ya en la partida, pausa > **VOICE CHAT**. Solo os oís cuando los dos lo tenéis encendido, y los dos necesitáis la 1.8 o posterior. Con **MICROPHONE** te callas y sigues oyendo. La primera vez, las gafas piden permiso para el micrófono. Solo se usa mientras los dos tenéis el chat encendido, y F3Quest no graba nada. Con amigos se recuerda encendido para la próxima visita; con desconocidos de las balizas públicas hay que encenderlo cada vez.

También podéis usar el chat de las gafas: pausa > **SHARE MY META NAME** le enseña a tu amigo tu nombre de usuario de Meta, para que os sigáis y os llaméis desde el menú de las gafas. Solo se envía si tú lo eliges.

### Cuándo se conecta a internet
- Al abrirse, una vez, para preguntar a GitHub si hay una versión nueva, y cuando pulsas Update.
- Si usas el cooperativo por internet o miras las balizas públicas: pasa por un servidor de salas en Cloudflare, también vuestra voz si encendéis el chat y las gafas no consiguen hablarse directamente. Sin internet, el resto del juego funciona igual.
- Si le dices a TrAsToRiLlo que abra su página, se abre Ko-fi en el navegador de las gafas.

## Controles

| Mando | Acción |
|---|---|
| Stick izquierdo | Andar hacia donde miras; en los menús, moverte por la lista y las páginas |
| Stick izquierdo pulsado | Agacharse o levantarse |
| Stick derecho | Girar; en los mapas del Pip-Boy, **mover el mapa** |
| Stick derecho pulsado | Encender o apagar correr |
| Gatillo derecho | Con un arma, disparar o golpear. Sin arma, un toque habla o activa lo que miras, y mantenido sirve para dar puñetazos. En el Pip-Boy, **pestaña siguiente** |
| Gatillo izquierdo | V.A.T.S.; sin arma, un toque abre V.A.T.S. y mantenido sirve para dar puñetazos. En el Pip-Boy, **pestaña anterior** |
| A | Abrir, hablar, coger, aceptar; en un diálogo, pasar la frase |
| B | Saltar; sentado, **levantarte**; en un menú, volver o cerrar |
| X | Recargar; en el Pip-Boy, **ir al mapa del mundo** (otra vez: al mapa local) |
| Y | Un toque: abrir el Pip-Boy. Mantenido: encender o apagar su luz, que alumbra hacia donde apunta la mano izquierda. En un menú: más opciones |
| Agarre derecho | Agarrar objetos sueltos (al abrir la mano se sueltan o se lanzan); arrastrar un cadáver; recolocar la pantalla del Pip-Boy abierto. En la cadera o por encima del hombro, guardar o sacar un arma; con el sitio ocupado, mantenlo 0,7 segundos y el arma que estaba ahí va al inventario |
| Agarre izquierdo | Agarrar, lanzar y arrastrar, como el derecho. En el pecho, sacar un estimulante. En el cañón de un arma larga, sujetarla con las dos manos |
| Botón de menú izquierdo | Un toque: pausa. **Mantenido: abrir el mapa del mundo** |

- **V.A.T.S. (modo Classic, el de fábrica):** el gatillo izquierdo para el mundo y muestra al enemigo delante de ti, con el porcentaje de cada parte. El stick izquierdo cambia de parte, el derecho cambia de enemigo, el gatillo derecho añade un disparo, A los ejecuta y B quita el último o sale.
- **V.A.T.S. (modo Aim):** se elige en **Settings > V.A.T.S.** Apuntas con el arma o eliges con el stick derecho, el gatillo derecho añade disparos, A o el gatillo izquierdo los ejecutan y B quita el último o sale.
- **Puñetazos:** sin arma equipada, mantén apretado el gatillo de una mano y lanza el golpe con ella. Las armas cuerpo a cuerpo se usan igual, con el gatillo derecho.
- **Minas:** las armadas pitan al acercarte. Mírala y pulsa A para desactivarla y guardártela.
- **Levantarse de un asiento:** pulsa B, o empuja el stick izquierdo un momento.
- **Mapa:** muévelo con el stick derecho. Sobre un sitio que ya conoces, A viaja allí (pide confirmarlo); en cualquier otro punto, A pone el marcador. Y cambia el zoom.
- **Con algo en la mano derecha** no puedes disparar, golpear ni usar V.A.T.S.
- **Menús:** elige con el stick izquierdo y acepta con A. En los diálogos, los mensajes y la pantalla de título también vale el gatillo derecho.
- Si pulsas los dos sticks durante 3 segundos en el exterior, sale un puntero láser de depuración. Se quita igual.

## Novedades desde la 2.0.0

Versión 2.2.0 (código 47). Las partidas anteriores valen igual.

**Nuevo en la 2.2.0: un secreto para dos**
- TrAsToRiLlo ha plegado algo demasiado grande para cualquier mesa y lo ha soltado. Pregúntale por ello en Megaton, trae a un amigo y mirad al cielo. Solo se descubre jugando con un amigo, y los dos necesitáis la 2.2.0.
- **Perros:** los ojos de Albóndiga y de otros perros ya no flotan fuera de su sitio.
- **Estabilidad:** corregido un error de memoria en los gestos de la cara, que podía darse después de cruzarse con más de 400 personajes en una sesión.

**De la 2.1.6: tono de piel, Pip-Boy y el puente de Rivet City**
- **Tono de piel:** los personajes de piel oscura, como Jonas, salían mucho más claros de lo que son. Ahora cada uno tiene el tono que le da el juego. El de tu personaje puede cambiar un poco en una partida ya empezada.
- **Pip-Boy:** su pantalla ya no se queda suelta en el aire. Si la sueltas lejos de la muñeca, vuelve sola a su sitio, y si ya la tenías suelta se coloca al abrir el Pip-Boy. Los ajustes pequeños de posición se respetan.
- **Puente de Rivet City:** ya no lo atraviesas al volver a la zona o al cargar una partida con el puente ya girado.
- En el exterior, las rendijas más estrechas que tu cuerpo ya no te hacen caer ni te dejan parado.

**De la 2.1.5: ya no te quedas en el fondo del río**
- En el exterior, si caías a un agua muy honda, como la de Rivet City, el juego dejaba de detectar el agua y te quedabas andando por el fondo. Ahora nadas a cualquier profundidad y, si no haces nada, subes solo.
- Si una partida te dejó ahí abajo, cárgala y podrás salir nadando.
- A esa profundidad ahora también se acaba el aire (unos 20 segundos): nada hacia arriba, mirando a la superficie.

**De la 2.1.4: menús más fáciles de leer** (en **Settings > Display**)
- **Menu Position:** con `Fixed`, los menús de conversaciones, mensajes y ordenadores se quedan quietos donde se abrieron, en vez de seguir a la cabeza. Vuelven a ponerse delante si centras la vista, o si les das la espalda o te alejas un rato.
- **Menu Size** y **Menu Distance:** cambian el tamaño y la distancia de los menús, los subtítulos y los avisos.
- De fábrica, todo queda como antes.

**También nuevo: rocas y fundas** (de la 2.1.3, que no se publicó)
- Las rocas grandes del exterior ya no se atraviesan ni te dejan encerrado. Si una partida te dejó dentro de una, puedes salir andando.
- Con las fundas llenas ya no hace falta soltar un arma para cambiarla: mantén el agarre 0,7 segundos en el sitio ocupado y la que estaba ahí va al inventario.
- Elegir un arma en el Pip-Boy con las fundas llenas ya no quita la que llevas en una de ellas.

**De la 2.1.2: menos trabajo para la gráfica en el Yermo, en el modo Quality**
- Lo que está a más de unos 64 metros se pinta de una forma más sencilla, que debería verse igual y cuesta la mitad o menos.
- Las sombras del sol gastan menos, y se aligeran solas cuando la gráfica va justa.

**Sombras del sol, en el modo Quality**
- Al aire libre, los edificios, postes, árboles, rocas y tejados dan sombra de verdad, y se mueve con la hora. De noche, la luna también da un poco.
- Llegan a unos 64 metros a tu alrededor. Tus manos y tu arma se oscurecen cuando estás a la sombra.
- Los personajes conservan su sombra suave en el suelo.

**Más detalle de cerca**
- Las armas que empuñas y tus manos usan las texturas de primera persona de tu copia del juego.
- En Quality, las caras se ven con más detalle.

**Arreglos**
- Las botellas y otros cristales ya no se ven a través de los que tienen delante.
- Los armarios con cristal ya no se ven por dentro como si les faltara una cara.

**Origami**
- El reloj de cuco ahora cuelga de una pared del bar de Moriarty.

¿Vienes de la 1.9.0 o anterior? Mira también las novedades de la [2.0.0](https://github.com/Trastorillo/F3Quest/releases/tag/v2.0.0) (TrAsToRiLlo en Megaton, ordenadores y mejor imagen), la [1.9.0](https://github.com/Trastorillo/F3Quest/releases/tag/v1.9.0) (arreglos del Refugio y botones nuevos), la [1.8.0](https://github.com/Trastorillo/F3Quest/releases/tag/v1.8.0) (chat de voz, trofeos y kit de reparación), la [1.7.5](https://github.com/Trastorillo/F3Quest/releases/tag/v1.7.5) (figuras de origami), la [1.7.3](https://github.com/Trastorillo/F3Quest/releases/tag/v1.7.3) (modo Quality, 72 o 90 Hz y la linterna del Pip-Boy), la [1.6.2](https://github.com/Trastorillo/F3Quest/releases/tag/v1.6.2) (importar partidas del PC y Pip-Boy en grande), la [1.6.1](https://github.com/Trastorillo/F3Quest/releases/tag/v1.6.1) (armas en el cuerpo, miras y puñetazos), la [1.5.1](https://github.com/Trastorillo/F3Quest/releases/tag/v1.5.1) (elegir con qué personaje viajas), la [1.5](https://github.com/Trastorillo/F3Quest/releases/tag/v1.5) (el personaje del online, y cada uno ve al otro como es), la [1.4.2](https://github.com/Trastorillo/F3Quest/releases/tag/v1.4.2) (viaje directo a las balizas públicas), la [1.4.1](https://github.com/Trastorillo/F3Quest/releases/tag/v1.4.1) (los muertos ya no se hunden en el suelo), la [1.4](https://github.com/Trastorillo/F3Quest/releases/tag/v1.4) (texturas altas) y la [1.3](https://github.com/Trastorillo/F3Quest/releases/tag/v1.3) (el modo Performance 2 y el menú de pausa nuevo).

## Fallos conocidos
- **La novedad secreta de la 2.2.0 no se ha probado en las gafas.** Se ha comprobado en el PC, con partidas simuladas y capturas, pero lo que se ve en el cielo lo pinta en las gafas un código que nadie ha visto funcionar todavía. Los arreglos de los perros y de los gestos también se han comprobado solo en el PC. Si algo falla, cuéntalo en *Issues*, si puede ser sin destripar la sorpresa.
- **Los arreglos de la 2.1.6 solo se han comprobado en el PC, todavía no jugando con las gafas.** Si ves algo raro en la piel, el Pip-Boy o el puente, cuéntalo en *Issues*.
- Hay un aviso de cierre del juego durante el examen G.O.A.T. que aún no tiene causa conocida ni arreglo. Guarda antes de empezarlo.
- En el puente de Rivet City quedan huecos de verdad junto a un borde, en las dos uniones: crúzalo por el centro.
- Lo nuevo de la 2.1.5 se comprobó en el PC con los datos de Rivet City.
- La 2.1.4 se ha jugado en las gafas en Megaton y Springvale, sin errores. Las rocas y las fundas se han comprobado sobre todo en el PC, y falta probar más los menús quietos en conversaciones y ordenadores. Si algo va mal, cuéntalo en *Issues*.
- La brújula, el nombre de lo que miras y el aviso de sigilo siguen yendo con la vista, también con los menús quietos.
- Las sombras del sol se han probado en las gafas en Springvale y en Megaton; en otros sitios, solo en el PC. En el centro de Springvale, la gráfica aún va justa en Quality y a ratos baja de 36 a unas 31 imágenes por segundo. Si notas tirones, vuelve a **Performance**.
- Los ordenadores se han probado sobre todo en el PC. Si algo va mal en las gafas, cuéntalo en *Issues*.
- El chat de voz, los trofeos y el kit de reparación **solo se han probado en el PC**. En las gafas falta comprobar el micrófono, el permiso y si se cuela eco de los altavoces. Si algo va mal, apaga **VOICE CHAT** en la pausa y cuéntalo en *Issues*.
- Las notas de las figuras de origami solo se han probado en el PC. En las gafas se han visto figuras de Megaton; las de otros sitios, en el PC.
- En Quality, la gráfica va justa delante de la puerta de Megaton: a 90 Hz baja la fluidez ahí. Si notas tirones o calor, pon 72 Hz o vuelve a **Performance**.
- Las lámparas de Quality se han probado en las gafas en Megaton. En otros sitios, como Paradise Falls o Point Lookout, solo en el PC.
- Importar partidas del PC solo se ha probado con una partida fabricada para la prueba, no con una real. Si algo no pasa bien, cuéntalo en *Issues*; tu partida del PC no corre peligro.
- Los gestos con las manos, las miras, los puñetazos y lo nuevo de la 1.6.2 se han probado sobre todo en el PC. Las distancias de la cadera, el hombro y el pecho pueden necesitar ajustes, y mirar por una mira puede bajar la fluidez.
- Los modos de imagen, las texturas altas y los cuerpos sobre el suelo se han probado en las gafas; lo demás, sobre todo en el PC, con pruebas automáticas. Las misiones pueden tener fallos que ahí no se ven: guarda a menudo y en huecos distintos.
- El cooperativo es una alfa: ya se ha jugado por internet entre dos gafas, pero las novedades de la 1.5 y la 1.5.1 solo se han probado en el PC. Falta probar también compartir el nombre de Meta, y que el chat de voz de las gafas siga sonando con el juego abierto.
- Lo que el anfitrión mueve con la mano, el visitante lo ve donde estaba.
- Las texturas altas aún no se han medido en el Yermo abierto. Si notas tirones o los objetos tardan en aparecer, vuelve a **Normal**.
- Al llegar a la plaza de Megaton puede haber un tirón breve.
- Con SpaceWarp puede verse una franja muy fina del fondo que se mueve pegada a las manos o a las letras.
- En algún rincón estrecho, sobre todo en Raven Rock, te puedes quedar encajado. Si pasa, carga la última partida.
- Alguna criatura de Mothership Zeta no cambia de tamaño.
- La fluidez varía según la zona. En Custom, el suavizado se suspende mientras SpaceWarp genera fotogramas.
- Al asomarte por una puerta, algún objeto pequeño puede aparecer un instante tarde.
- Al pegarte mucho a alguien, el texto queda a unos 25 cm y puede cansar la vista. En sitios muy llenos, algún subtítulo aún puede quedar detrás de un mueble.
- El puño americano y los puños de pinchos pueden no verse en la mano.
- Al correr agachado, una rodilla queda en el suelo, y los pies aún pueden hundirse junto a rocas y escalones.
- Los cuerpos que ya se habían hundido en una partida guardada con una versión anterior siguen hundidos.
- Algunos cuerpos caen mal, sobre todo los de criaturas, o dan un pequeño salto al morir junto a un mueble.
- La hombrera de la servoarmadura puede taparte la vista en reposo.
- La escopeta de balines no tiene animación de recarga.
- En el pasillo del cumpleaños, Beatrice puede repetir sus frases.
- En el Refugio, junto a una puerta sin salida, queda un punto por el que te puedes caer.

**Opciones con archivos.** Crea estos archivos en `Android/data/io.f3quest/files` y reinicia la app:
- `sin_exposicion` (vacío): quita la exposición automática, si los interiores salen demasiado claros u oscuros.
- `sin_brujula` (vacío): quita la brújula.
- `tamano_pipboy` (con un número de 0.8 a 1.6): cambia el tamaño del Pip-Boy; de fábrica es 1.3.

## Agradecimientos
F3Quest no existiría sin estos proyectos:
- Fallout 3, de Bethesda Game Studios. F3Quest no incluye nada del juego ni está afiliado a Bethesda ni a ZeniMax.
- [f3_decomp](https://github.com/momusdigital/f3_decomp), la decompilación de Fallout 3, usada solo como referencia.
- [FRIK](https://www.nexusmods.com/fallout4/mods/53464) (Fallout 4 VR), la inspiración del cuerpo con IK y los dedos.
- [VRIK](https://www.nexusmods.com/skyrimspecialedition/mods/23416) (Skyrim VR), el cuerpo con IK y los gestos de la mano.
- [Fallout: New Virtual Reality](https://www.nexusmods.com/newvegas/mods/91589) (New Vegas), por enseñar cómo se juega un Fallout de esta época en VR.
- [FNVVRMC](https://www.nexusmods.com/newvegas/mods/100085) (New Vegas), por la idea de las armas en el cuerpo, el estimulante en el pecho, sujetar el arma con las dos manos y las miras. No se ha copiado código.
- [xEdit](https://github.com/TES5Edit/TES5Edit), por su documentación del formato de las partidas de PC. No se ha copiado código.
- [FO3WithMe](https://github.com/Marcm2003/FO3WithMe) y [Strikers-Quest-MR](https://github.com/LanceSweatpants/Strikers-Quest-MR), por las ideas para el cooperativo. No se ha copiado código.
- Los diseñadores de las figuras de origami: Jacky Chan (bulldog), Roman Diaz (zorro, gorrión, vaca, calavera de vaca, caballito de mar y unicornio), Han Ji Woo (arpía), Gen Hagiwara (violín), Eric Joisel (ratón), Shun Kato (barco), Kyohei Katsuta (boda de zorros, novia, novio y panda rojo), Ronald Koh (conejo), Robert Lang (búho, cuco y reloj de cuco), Meng Weining (dragón), Chuya Miyamoto (la Muerte), Wonseon Seo (pez mariposa y ballena) y Hojyo Takashi (buda y violinista). Falta por identificar al del grifo: si lo sabes, cuéntalo en *Issues*. Plegado y escaneos de [Trastorillo](https://sketchfab.com/trastorillo), con licencia [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).
- Bibliotecas incluidas: [OpenXR SDK](https://github.com/KhronosGroup/OpenXR-SDK) (Khronos Group), [stb_vorbis](https://github.com/nothings/stb) (Sean Barrett), [dr_mp3](https://github.com/mackron/dr_libs) (David Reid) y [FFmpeg](https://ffmpeg.org) 7.1.1 (LGPL 2.1 o posterior), sin modificar y solo para los vídeos Bink.

---

# English

**F3Quest 2.2.0** is a free engine that runs on the Quest 3 itself, no PC needed. It is still in development: you can play it, but there is work left to do (see *Known issues*).

**You need your own copy of Fallout 3 for PC.** The APK contains no game files. It has been tested with the English GOG version 1.7.0.3. Voices, dialogue and subtitles are in the language of your copy. The engine's own menus are in English.

> **Saves:** saves from earlier versions open in this one, but **saves made with this version may not open in earlier ones**. Do not remove a DLC from `Data` once you have saved with it. To be safe, save in a new slot and keep your earlier ones.

## How to use it

### 1. Install the APK
1. Turn on developer mode for your Quest in the Meta Horizon phone app.
2. Connect the headset to your PC by USB and accept the debugging prompt inside the headset.
3. Download `F3quest.apk` (below, under *Assets*) and install it with SideQuest or `adb install -r F3quest.apk`.

**If you already have an earlier version:** install this one over it. It has the same signature, so it updates without uninstalling. **Do not uninstall the app: that would delete your saves.**

### 2. Copy your game files
On your PC, open the Fallout 3 folder and find `Data`. On the headset, create a folder, for example `Download/Fallout3/Data`, and copy these into it without renaming them:

| File or folder | What it is for |
|---|---|
| `Fallout3.esm` | **Required** |
| `Fallout - Meshes.bsa` | **Required** |
| `Fallout - Textures.bsa` | **Required** |
| `Fallout - Misc.bsa` | **Required** |
| `Fallout - Sound.bsa` | Sound effects |
| `Fallout - Voices.bsa`, `Fallout - MenuVoices.bsa` | Voices |
| `Music` folder | Music |
| `Video` folder | Intro video |
| `Anchorage`, `ThePitt`, `BrokenSteel`, `PointLookout`, `Zeta` (`.esm`, `- Main.bsa` and `- Sounds.bsa`) | DLC, if you own them |

The easiest way is to copy the whole `Data` folder.

### 3. First launch
1. Open **F3Quest** on the headset (in the library, under the *Unknown sources* filter).
2. Press **Choose the Data folder**, open the folder you copied and grant permission. The folder that contains `Data` also works.
3. It should say **Data ready**. If a required file is missing, it tells you which one.
4. If you like, change turning (**Turning**: smooth or 45° snap) and posture (**Posture**). It always starts **Seated**, which raises your view to standing height.
5. Press **Play**. On the title screen, choose **New**.

After that, the app goes straight to the title screen. To return to this window and change the folder, choose **Settings > Data** there.

### 4. Save and load
The menu button on the left controller opens the pause menu: resume, save, load, settings, and switching between seated and standing. The game also saves automatically when you change area.

Each save in the list shows its picture and character details. Press **Y** to delete the selected one, after confirming. Saves made with earlier versions have no picture.

**Bring a save from your PC (experimental).** Copy your `.fos` files (on PC they are usually in `Documents/My Games/Fallout3/Saves`) to `Download` on the headset. On the title screen choose **Import** and pick one or more files. They appear under **Continue** and **Load**; the original file is not changed.

### 5. Settings
Open **Settings** from the title screen or the pause menu: difficulty, autosave, image mode, 72 or 90 Hz, brightness, colors, subtitles, menu position, size and distance, textures, volumes, turning, posture, laser dot, Pip-Boy size, hand gestures and V.A.T.S. The stick selects and changes values, A enters, B goes back and Y restores the defaults.

### 6. Update from the headset
From 0.5 on, **Settings > Update** on the title screen finds the latest version on GitHub and installs it over the one you have, with no PC and without deleting saves or settings. The first time, the headset asks for permission to let F3Quest install its own updates. The app closes when it finishes: open it again from your library.

From 1.0 on, the title screen tells you when a new version is out and asks if you want to install it.

If you are coming from beta.3 or earlier, install this version by hand, because those versions do not have the button.

### 7. Play with a friend (alpha)
A friend can travel to your game to help you. When they travel, they choose who goes: the character from their own game, who brings home whatever they earn, or a traveler who is just for online play and grows from visit to visit. You both need 1.0 or later, your own copy of the game and the same DLC.
1. **If you need help:** pause > **SEND HELP BEACON**. If you are online, you get a friend code.
2. **If you are answering:** on the same Wi-Fi, pause > **DETECT LOCAL FRIENDS** (formerly DETECT FRIEND BEACONS); from another home, pause > **ENTER FRIEND CODE**.
3. **To travel:** the beacon appears on the Pip-Boy of whoever is answering. Press **Y** > **World Map** > the beacon > **Travel**, twice, then choose which character goes. There must be no enemies nearby.
4. To finish: pause > **BACK TO MY OWN BUSINESS**.

There are also public beacons (**SEND PUBLIC BEACON**). To answer one: pause > **PUBLIC BEACONS**, pick someone, choose which character goes and you travel straight to their game. Anyone can see your character's name, level and location, and come to you. When you play online, the other player may see your IP address. It is for two players. Options that use the internet have a Wi-Fi icon.

**Finding each other:** while you play together, each of you sees the other on the compass, marked with a radio tower, and by name on the Pip-Boy maps.

**Talking while you play:** once your friend is in the game, pause > **VOICE CHAT**. You only hear each other when you both have it on, and you both need 1.8 or later. **MICROPHONE** mutes you while you keep listening. The first time, the headset asks for permission to use the microphone. It is only used while you both have voice chat on, and F3Quest records nothing. With friends it stays on for the next visit; with strangers from public beacons you have to turn it on every time.

You can also use the headset's own chat: pause > **SHARE MY META NAME** shows your friend your Meta username, so you can follow and call each other from the headset's menu. It is only sent if you choose to.

### When it connects to the internet
- When it opens, once, to ask GitHub whether there is a new version, and when you press Update.
- If you use online co-op or look at public beacons: it goes through a room server on Cloudflare, including your voices if you turn on voice chat and the headsets cannot connect directly. Without internet, the rest of the game works the same.
- If you tell TrAsToRiLlo to open his page, Ko-fi opens in the headset's browser.

## Controls

| Controller | Action |
|---|---|
| Left stick | Walk where you are looking; in menus, move through the list and pages |
| Left stick click | Crouch or stand up |
| Right stick | Turn; on the Pip-Boy maps, **move the map** |
| Right stick click | Turn running on or off |
| Right trigger | With a weapon, fire or strike. Unarmed, tap it to talk or activate what you are looking at, or hold it to punch. In the Pip-Boy, **next tab** |
| Left trigger | V.A.T.S.; unarmed, tap it for V.A.T.S. or hold it to punch. In the Pip-Boy, **previous tab** |
| A | Open, talk, pick up, accept; in dialogue, skip the line |
| B | Jump; when seated, **stand up**; in a menu, go back or close |
| X | Reload; in the Pip-Boy, **go to the world map** (again: local map) |
| Y | Tap: open the Pip-Boy. Hold: turn its light on or off; it shines where your left hand points. In a menu: more options |
| Right grip | Grab loose objects (open your hand to drop or throw them); drag a body; reposition the open Pip-Boy screen. At your hip or over your shoulder, put away or draw a weapon; if the holster is full, hold it for 0.7 seconds and the weapon that was there goes to your inventory |
| Left grip | Grab, throw and drag, like the right one. At your chest, take out a stimpak. On the barrel of a long gun, hold it with both hands |
| Left menu button | Tap: pause. **Hold: open the world map** |

- **V.A.T.S. (Classic mode, the default):** the left trigger stops the world and shows the enemy in front of you, with a percentage for each body part. The left stick changes body part, the right stick changes enemy, the right trigger adds a shot, A fires them all, and B removes the last one or exits.
- **V.A.T.S. (Aim mode):** choose it in **Settings > V.A.T.S.** Aim with your gun or pick with the right stick, the right trigger adds shots, A or the left trigger fires them, and B removes the last one or exits.
- **Punching:** with no weapon equipped, hold one hand's trigger and swing that hand. Melee weapons work the same way, with the right trigger.
- **Mines:** armed mines beep when you get close. Look at one and press A to disarm it and keep it.
- **Getting up from a seat:** press B, or push the left stick for a moment.
- **Map:** move it with the right stick. Over a place you have discovered, A travels there (it asks you to confirm); anywhere else, A places your marker. Y changes the zoom.
- **While holding something in your right hand**, you cannot shoot, hit or use V.A.T.S.
- **Menus:** choose with the left stick and accept with A. In dialogue, messages and the title screen the right trigger works too.
- Holding both sticks down for 3 seconds outdoors shows a debug laser pointer. Do the same to hide it.

## What's new since 2.0.0

Version 2.2.0 (code 47). Your earlier saves still work.

**New in 2.2.0: a secret for two**
- TrAsToRiLlo folded something too big for any table, and let it go. Ask him about it in Megaton, bring a friend and look up at the sky. You can only discover it by playing with a friend, and both of you need 2.2.0.
- **Dogs:** Dogmeat's eyes, and those of other dogs, no longer float out of place.
- **Stability:** fixed a memory error in facial expressions that could happen after meeting more than 400 characters in one session.

**From 2.1.6: skin tones, the Pip-Boy and the Rivet City bridge**
- **Skin tones:** characters with dark skin, such as Jonas, looked much lighter than they should. Everyone now has the tone the game gives them. Your own character's tone may change slightly in a game you had already started.
- **Pip-Boy:** its screen no longer stays floating in the air. If you let go of it far from your wrist, it goes back on its own, and if yours was already loose, it goes back when you open the Pip-Boy. Small position adjustments are kept.
- **Rivet City bridge:** you no longer fall through it when you return to the area or load a save with the bridge already turned.
- Outdoors, gaps narrower than your body no longer make you fall or stop you.

**From 2.1.5: no more getting stuck on the river bed**
- Outdoors, if you fell into very deep water, like the river at Rivet City, the game stopped detecting the water and left you walking on the bottom. Now you swim at any depth and, if you do nothing, you float up.
- If a save left you down there, load it and you can swim out.
- At that depth you now run out of air too (about 20 seconds): swim up by looking at the surface.

**From 2.1.4: menus that are easier to read** (in **Settings > Display**)
- **Menu Position:** with `Fixed`, the menus for conversations, messages and computers stay where they opened instead of following your head. They come back in front of you if you recenter the view, or if you turn your back on them or move away for a moment.
- **Menu Size** and **Menu Distance:** change the size and distance of menus, subtitles and notices.
- By default, everything stays as it was.

**Also new: rocks and holsters** (from 2.1.3, which was not published)
- You can no longer walk through big outdoor rocks or get trapped inside them. If a save left you inside one, you can walk out.
- With full holsters, you no longer have to drop a weapon to swap it: hold the grip for 0.7 seconds at the full holster and the weapon that was there goes to your inventory.
- Picking a weapon in the Pip-Boy with full holsters no longer removes the one you carry in one of them.

**From 2.1.2: less work for the GPU in the Wasteland, in Quality mode**
- Anything more than about 64 metres away is drawn in a simpler way that should look the same and costs half as much or less.
- Sun shadows are cheaper, and they get lighter on their own when the GPU is close to its limit.

**Sun shadows, in Quality mode**
- Outdoors, buildings, poles, trees, rocks and roofs now cast real shadows that move with the time of day. At night, the moon casts faint ones too.
- They reach about 64 metres around you. Your hands and weapon get darker when you stand in the shade.
- Characters keep their soft shadow on the ground.

**More detail up close**
- The weapons you hold and your hands use the first-person textures from your own copy of the game.
- In Quality, faces show more detail.

**Fixes**
- Bottles and other glass no longer show through the ones in front of them.
- Cupboards with glass no longer look as if one of their sides were missing.

**Origami**
- The cuckoo clock now hangs on a wall in Moriarty's Saloon.

Coming from 1.9.0 or earlier? See what was new in [2.0.0](https://github.com/Trastorillo/F3Quest/releases/tag/v2.0.0) (TrAsToRiLlo in Megaton, computers and better visuals), [1.9.0](https://github.com/Trastorillo/F3Quest/releases/tag/v1.9.0) (Vault fixes and new buttons), [1.8.0](https://github.com/Trastorillo/F3Quest/releases/tag/v1.8.0) (voice chat, trophies and the repair kit), [1.7.5](https://github.com/Trastorillo/F3Quest/releases/tag/v1.7.5) (origami figures), [1.7.3](https://github.com/Trastorillo/F3Quest/releases/tag/v1.7.3) (Quality mode, 72 or 90 Hz and the Pip-Boy flashlight), [1.6.2](https://github.com/Trastorillo/F3Quest/releases/tag/v1.6.2) (importing PC saves and the large Pip-Boy), [1.6.1](https://github.com/Trastorillo/F3Quest/releases/tag/v1.6.1) (weapons on your body, scopes and punches), [1.5.1](https://github.com/Trastorillo/F3Quest/releases/tag/v1.5.1) (choose which character travels), [1.5](https://github.com/Trastorillo/F3Quest/releases/tag/v1.5) (the online character, and seeing each other as you really are), [1.4.2](https://github.com/Trastorillo/F3Quest/releases/tag/v1.4.2) (travel straight to public beacons), [1.4.1](https://github.com/Trastorillo/F3Quest/releases/tag/v1.4.1) (dead bodies no longer sink into the ground), [1.4](https://github.com/Trastorillo/F3Quest/releases/tag/v1.4) (high textures) and [1.3](https://github.com/Trastorillo/F3Quest/releases/tag/v1.3) (Performance 2 mode and the new pause menu) too.

## Known issues
- **The secret in 2.2.0 has not been tested on the headset.** It has been checked on PC, with simulated games and screenshots, but what you see in the sky is drawn on the headset by code nobody has seen running yet. The dog and facial expression fixes have also only been checked on PC. If something goes wrong, please tell us in *Issues*, without spoiling the surprise if you can.
- **The fixes in 2.1.6 have only been checked on PC, not played on the headset yet.** If something looks wrong with skin tones, the Pip-Boy or the bridge, please tell us in *Issues*.
- There is a report of the game closing during the G.O.A.T. exam. The cause is not known yet and it is not fixed. Save before you start it.
- The Rivet City bridge still has real gaps along one edge, at both joints: cross it down the middle.
- What was new in 2.1.5 was checked on PC with the Rivet City data.
- 2.1.4 has been played on the headset in Megaton and Springvale, with no errors. Rocks and holsters have mostly been checked on PC, and fixed menus still need more testing in conversations and on computers. If something goes wrong, please tell us in *Issues*.
- The compass, the name of what you look at and the stealth indicator still move with your view, even with fixed menus.
- Sun shadows have been tested on the headset in Springvale and Megaton; elsewhere, only on PC. In the middle of Springvale, the GPU is still close to its limit in Quality and the frame rate drops from 36 to about 31 at times. If you notice stutter, go back to **Performance**.
- Computers have mostly been tested on PC. If something goes wrong on the headset, please tell us in *Issues*.
- Voice chat, the trophies and the repair kit **have only been tested on PC**. The microphone, the permission prompt and possible speaker echo still need checking on the headset. If something goes wrong, turn off **VOICE CHAT** in the pause menu and tell us in *Issues*.
- The origami notes have only been tested on PC. Figures in Megaton have been seen on the headset; the ones elsewhere, on PC.
- In Quality, the GPU is close to its limit outside the Megaton gate: at 90 Hz the frame rate drops there. If you notice stutter or heat, use 72 Hz or go back to **Performance**.
- The Quality lamps have been tested on the headset in Megaton. In other places, such as Paradise Falls or Point Lookout, only on PC.
- Importing PC saves has only been tested with a save made for the test, not with a real one. If something does not come across properly, please report it under *Issues*; your PC save is not at risk.
- Hand gestures, scopes, punches and what was new in 1.6.2 have mostly been tested on PC. The hip, shoulder and chest distances may need adjusting, and looking through a scope may lower the frame rate.
- The image modes, high textures and bodies staying on the ground have been tested on the headset; the rest, mostly on PC with automated tests. Quests may have bugs those tests do not show: save often and in different slots.
- Co-op is an alpha: it has been played online between two headsets, but what is new in 1.5 and 1.5.1 has only been tested on PC. Sharing your Meta name, and whether the headset's own voice chat keeps working with the game open, are still untested too.
- If the host moves something by hand, the visitor still sees it where it was.
- High textures have not been measured in the open Wasteland yet. If you notice stutter or objects are slow to appear, go back to **Normal**.
- There may be a brief stutter when you reach the Megaton plaza.
- With SpaceWarp, you may see a very thin strip of the background moving along with your hands or with text.
- You can get stuck in some tight corners, mainly in Raven Rock. If it happens, load your last save.
- One creature in Mothership Zeta does not change size.
- Frame rate varies by location. In Custom mode, MSAA is suspended while SpaceWarp generates frames.
- When you lean through a doorway, a small object may appear a moment late.
- If you get very close to someone, the text sits about 25 cm away and may strain your eyes. In crowded places, a subtitle can still end up behind furniture.
- Brass knuckles and spiked knuckles may not be visible in your hand.
- When you run crouched, one knee stays on the floor, and your feet can still sink next to rocks and steps.
- Bodies that had already sunk in a save made with an earlier version stay sunk.
- Some bodies fall badly, especially creatures, or make a small jump when dying next to furniture.
- The power armor shoulder pad can block your view when your arms are at rest.
- The BB gun has no reload animation.
- In the hallway after the birthday party, Beatrice may repeat her lines.
- In Vault 101, next to a door that leads nowhere, there is still one spot where you can fall through the floor.

**Options set with files.** Create these files in `Android/data/io.f3quest/files` and restart the app:
- `sin_exposicion` (empty): turns off automatic exposure, if interiors look too bright or too dark.
- `sin_brujula` (empty): turns off the compass.
- `tamano_pipboy` (containing a number from 0.8 to 1.6): changes the Pip-Boy size; the default is 1.3.

## Thanks
F3Quest would not exist without these projects:
- Fallout 3, by Bethesda Game Studios. F3Quest includes nothing from the game and is not affiliated with Bethesda or ZeniMax.
- [f3_decomp](https://github.com/momusdigital/f3_decomp), the Fallout 3 decompilation, used only as a reference.
- [FRIK](https://www.nexusmods.com/fallout4/mods/53464) (Fallout 4 VR), the inspiration for the IK body and the fingers.
- [VRIK](https://www.nexusmods.com/skyrimspecialedition/mods/23416) (Skyrim VR), for its IK body and hand gestures.
- [Fallout: New Virtual Reality](https://www.nexusmods.com/newvegas/mods/91589) (New Vegas), for showing how a Fallout of this era plays in VR.
- [FNVVRMC](https://www.nexusmods.com/newvegas/mods/100085) (New Vegas), for the ideas of weapons on the body, the chest stimpak, two-handed aiming and scopes. No code was copied.
- [xEdit](https://github.com/TES5Edit/TES5Edit), for documenting the PC save format. No code was copied.
- [FO3WithMe](https://github.com/Marcm2003/FO3WithMe) and [Strikers-Quest-MR](https://github.com/LanceSweatpants/Strikers-Quest-MR), for co-op ideas. No code was copied.
- The designers of the origami figures: Jacky Chan (bulldog), Roman Diaz (fox, sparrow, Hereford cow, cow skull, seahorse and unicorn), Han Ji Woo (harpy), Gen Hagiwara (violin), Eric Joisel (mouse), Shun Kato (ship), Kyohei Katsuta (fox wedding, bride, groom and red panda), Ronald Koh (rabbit), Robert Lang (owl, cuckoo and cuckoo clock), Meng Weining (dragon), Chuya Miyamoto (grim reaper), Wonseon Seo (butterflyfish and whale) and Hojyo Takashi (Buddha and violinist). The designer of the griffin is still to be identified: if you know, please tell us in *Issues*. Folded and scanned by [Trastorillo](https://sketchfab.com/trastorillo), licensed [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).
- Included libraries: [OpenXR SDK](https://github.com/KhronosGroup/OpenXR-SDK) (Khronos Group), [stb_vorbis](https://github.com/nothings/stb) (Sean Barrett), [dr_mp3](https://github.com/mackron/dr_libs) (David Reid) and [FFmpeg](https://ffmpeg.org) 7.1.1 (LGPL 2.1 or later), unmodified and used only for Bink videos.


