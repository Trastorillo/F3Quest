# Continuar desde F3Quest 2.4.1

Comprueba la rama y el commit antes de empezar. La versión publicada es la etiqueta `v2.4.1` (APK 55). La elección de habilidades tras el G.O.A.T., S.P.E.C.I.A.L. y la subida de nivel se abren delante de ti, no en la muñeca.
Consulta el [README](README.md) para instalar, compilar y revisar los controles.

## Pruebas recomendadas en Quest 3

1. Actualizar sobre 2.3.0 y cargar una partida anterior con los mismos DLC. Guardar en otra ranura y volver a cargar.
2. Acercarse a una orilla con personajes que nadan y con criaturas que evitan aguas profundas. Comprobar la salida a tierra y las rutas durante el combate.
3. Girar la cabeza junto al agua y alejarse de la orilla. Revisar la transición del reflejo y la fluidez en ambos ojos.
4. Comprobar que Port Dev empieza apagado y que se mantiene la hora elegida. Probar Live Report con el autor disponible y cancelar la solicitud.
5. Registrar la versión, el lugar, la partida utilizada y los pasos para reproducir cada fallo. Contrastar el resultado con [MISIONES.md](MISIONES.md).

## Archivo de desarrollo

Las notas siguientes describen versiones anteriores. El clima, la hora, el combate y el Pip-Boy ya están integrados.

## Plan original de diciembre sobre clima y hora del día en el exterior, y FaceGen

Nota para quien continúe el proyecto (diciembre de 2026). El README.md explica qué es F3Quest, cómo se compila
y cómo se prepara en las Quest. Léelo primero.

**Estado (8 de diciembre de 2026).** Funcionan en las gafas los interiores, los exteriores (EXTERIORES.md), las
puertas en los dos sentidos (salir del Refugio 101 al Yermo y volver a entrar), las puertas que se abren con la
animación de su modelo (también la del Refugio con forma de engranaje), los personajes con su animación
de reposo, las criaturas, el sonido (también el del exterior), el cuerpo del jugador con brazos IK, el Pip-Boy, la
pistola de 10 mm, andar y agacharse. Lo que sigue, por orden de interés:

0. **Partida nueva (INICIO.md):** el nacimiento en el Refugio 101 (CG00) ya se juega entero en el PC
   (`f3info partida`) y está montado en las gafas: voces, subtítulos, elección de sexo con una caja de botones y
   carteles para el editor de cara y los vídeos. Falta probarlo en las gafas; después, efectos de imagen,
   paquetes de IA y CG01.
0b. **Rendimiento (9 de diciembre de 2026):** los interiores descartan lo que queda fuera de la vista de cada ojo
   (`android/frustum.h`, el mismo recorte que el exterior) y hay foveación fija alta y dinámica (`XR_FB_foveation`).
   Cada 5 s el registro escribe `rendimiento: fps, CPU ms, pintadas/descartadas por ojo` (`adb logcat -s F3Quest`).
   Medido en las gafas (escena del parto): 72 fps estables, GPU al 22-26 %, CPU 2,5-9 ms por fotograma;
   por ojo se pintan 20-450 de las ~1.185 colocaciones. No hace falta reproyección por ahora.
   Quedan tirones sueltos de 15-28 ms (posiblemente la decodificación síncrona de las voces OGG).
1. Exterior: clima (CLMT/WTHR) y hora del día en vez de la luz fija de mediodía; los sonidos de la región
   según el tiempo y la hora (RDSD trae indicadores que ahora no se miran); árboles lejanos del LOD.
2. Caras con FaceGen. Ahora todos tienen la cara por defecto de la raza.
3. Menú del Pip-Boy sobre la pantalla del modelo e inventario.

Las secciones de abajo son el historial de cada paso, por si hace falta el detalle.

## Normas del proyecto

- El APK no lleva código ni datos propietarios. Los datos del juego los elige el usuario al arrancar, con el selector
  de carpetas de Android. En las gafas de prueba están en /sdcard/Download/F3Quest/Data.
- La decompilación de Fallout 3 (github.com/momusdigital/f3_decomp) solo se consulta para entender formatos y
  comportamiento. No se copia nada de ella.
- Los comentarios del código van en castellano.
- Antes de tocar las gafas, valida en el PC con `f3info`: es más rápido y no necesita las Quest.

## Dónde estamos

Ya funcionan en las Quest:

- las celdas interiores, con su iluminación y su niebla;
- las colisiones;
- las puertas, que se abren con el gatillo derecho o con A (con su animación "Open"/"Close", src/world/door_anim.h),
  y las que cambian de celda;
- los personajes (NPC_): esqueleto, cuerpo, cabeza, ojos, pelo, ropa y Pip-Boy.

Los personajes salen quietos, en el primer fotograma de la animación de reposo
(`meshes\characters\_male\locomotion\mtidle.kf`).

En el PC la animación ya está resuelta (en src/world/actor.cpp):

- `f3::rigWorld(rig, t, world)` da la posición de cada hueso del esqueleto en el instante t. La animación va en
  bucle y dura 4 s.
- `f3::skinPalette(shape.skin, world, pal)` da las matrices de piel de cada forma, una por hueso.
- Cada forma de un personaje tiene piel. Las piezas rígidas (ojos, pelo, sombreros, Pip-Boy) llevan un solo hueso.
- `NifShape::rawPositions` y `rawNormals` son los vértices sin deformar.
- `skin.vBone` y `skin.vWeight` traen 4 huesos y 4 pesos por vértice. **Los pesos no suman 1, porque se recortan
  a 4: hay que normalizarlos.**
- `CellScene::modelRig[modelo]` indica qué entrada de `scene.rigs` anima ese modelo (-1 si no se anima).
- Cada colocación de personaje tiene `actor = true` y un desfase `animPhase`, para que no respiren todos a la vez.

Comprobación en el PC:

```
build-pc\f3info.exe cell <Data> Vault101d detalle
```

Esa orden debe imprimir una línea `piel en GPU: error en t=0 0.000 ...`, con un máximo de unos 25 huesos por forma.

## Lo que falta (todo en android/main.cpp)

1. **Formato de vértice.** En `uploadSome`, pasa el paso de vértice de 36 a 44 bytes:
   - índices de hueso como u8×4, en location 4;
   - pesos como u8×4 normalizados, en location 5.

   Para las formas con piel de modelos con `scene.modelRig[mi] >= 0` y como mucho 64 huesos, sube `rawPositions` y
   `rawNormals` en vez de las posiciones ya deformadas. Guarda en `GpuShape` si la forma lleva piel, y su índice de
   modelo y de forma.
2. **Shader.** Añade `uniform int uSkinned;` y `uniform vec4 uBones[192];` (3 filas de una matriz 3×4 por hueso, con
   la escala incluida). Normaliza los pesos y deforma la posición y la normal antes de aplicar `uModel`.
3. **Cada fotograma**, por cada colocación con `actor`, antes del bucle de cada ojo:
   - llama a `f3::rigWorld(scene.rigs[ri], app.animTime + p.animPhase, world)`;
   - por cada forma, llama a `f3::skinPalette` y sube las filas con `glUniform4fv`;
   - avanza `app.animTime += dt`.
4. **Compilar y probar:**
   - PC: `cmd /c tools\build_pc.cmd`
   - APK: `python tools/build_apk.py`
   - Instalar: `adb install -r` con el APK de `dist\`

   La prueba es entrar en Vault101d: los NPC deben respirar y moverse con la animación de reposo.

**Hecho y probado en las gafas (4 de diciembre de 2026):** los NPC respiran con la animación de reposo, y el pelo y el Pip-Boy quedan en su sitio. Las paletas cuestan unos 0,2 ms por fotograma en Vault101d. Al aparecer, la cabeza del jugador se lleva al punto de inicio, para no quedar dentro de una pared si el jugador no está en el centro de su zona de juego.
## Después de esto (por orden de interés)

1. Criaturas (ACRE / CREA): montaje hecho en `ActorBuilder::buildCreature` (esqueleto MODL, piezas NIFZ,
   reposo `mtidle.kf` de su carpeta). Falta comprobarlas en las gafas y revisar las que fallen con
   `f3info creatures <Data>`.
2. Caras con FaceGen. Ahora todos tienen la cara por defecto de la raza.
3. ~~Colisión con los personajes~~ (hecho: un cilindro por NPC, `f3info walk` lo comprueba).
4. ~~Exteriores (mundo, terreno, LOD)~~ (hecho, con puertas de ida y vuelta y sonido: ver EXTERIORES.md).
5. Menú del Pip-Boy. Hay un prototipo en `android/pipboy.cpp` (Y abre, B cierra, X cambia de pestaña). El panel va pegado a la pose de agarre de la mano izquierda y **todavía no está bien colocado**: se colocará sobre el modelo del Pip-Boy cuando el jugador tenga cuerpo.
6. Sonido: hecho lo básico (ver abajo).

## Cuerpo del jugador, salto y colisión con personajes (rama claude/cuerpo-salto)

Hecho el 5 de diciembre de 2026 y probado en el PC; **falta probarlo en las gafas**.

- **Colisión con personajes:** cada cilindro sale de la caja de su modelo (radio ≈ 0,25·(ancho+fondo), alto =
  Z máx.), así que una cucaracha ya no ocupa lo mismo que un behemoth. En el exterior también chocan los de las
  8 celdas vecinas (`CollisionWorld::pushOutActors`). `f3info walk <Data> Vault101d`: 7 de 7 sin atravesar.
- **Salto:** botón B (los controles están en la tabla del README), solo desde el suelo. fJumpHeightMin no viene en Fallout3.esm: se usan
  64 unidades (~0,9 m) con la gravedad del motor (1400 u/s²). Mientras sube no se pega al suelo y el techo lo
  para (`CollisionWorld::ceilingHeight`). `f3info walk` lo mide: sube 61, 0,58 s en el aire.
- **Andar y correr** (`src/world/player_move.*`): el stick derecho pulsado enciende y apaga correr (`src/world/stick_clicks.h`) y
  el izquierdo dice cuánto: andando, el paso entero desde medio stick; corriendo, en proporción. Las piernas, los pasos e
  IsRunning van con la velocidad real (corre desde 2 veces el paso de andar). Con los GMST del ESM: fMoveBaseSpeed 77 u/s, por fMoveRunMult 4 (308 u/s, 4,4 m/s) y por fMoveSneakMult 0,57
  agachado; las piernas tullidas y SpeedMult también cuentan, y con demasiado peso no se corre. El peso de lo
  puesto (ropa y arma, no el inventario entero) frena: con el arma en la mano, hasta un 40 % con 150 lb o más; sin arma, hasta
  un 30 % y se va a x1,1. La cuenta es una sola para el jugador y los personajes (`PlayerMoveSettings::walkSpeed`). Esos
  ajustes (fMoveWeight*, fMoveEncumEffect*, fMoveNoWeaponMult) no están en ningún ESM: son los de la documentación del GECK.
  `f3info correr` recorre además la celda entera andando y dice dónde se cae al vacío (`--havok`, con la colisión del
  original, para saber si el hueco es del nivel). Una pared no se cruza nunca desde su cara de delante, y donde debajo no hay
  nada sostiene lo que haya a menos del radio del cuerpo (rendijas entre piezas, escombros empinados). Faltan las paredes
  invisibles del original (CollisionMarker, unas 1.100 referencias) y mirar si por una rendija se cae a un piso de abajo.
  Pendiente de decidir: el original va más lento o más rápido hacia atrás y de lado según el arma. `f3info correr <Data>
  <celda>` lo mide y prueba la colisión a esa velocidad; `f3info body`, las piernas corriendo.
- **Cuerpo** (`src/world/player_body.*`, pintado en `android/main.cpp`): el NPC_ Player con `VaultSuit101`, su
  Pip-Boy y el guante, sin las formas de la cabeza. Va bajo los ojos (la cabeza 10 unidades por detrás), gira con
  la cabeza pasados ~35° y se hunde si el jugador se agacha. Brazos con IK de dos huesos a la pose de agarre de
  cada mando; el antebrazo coge el giro de la muñeca (el Pip-Boy la sigue), el brazo se estira hasta un 20 % y
  los dedos se cierran sobre el mando.
  `f3info body <Data> <salida>` monta y posa el cuerpo con mandos de prueba y deja PNG de frente y desde los ojos.

Lo siguiente:

1. Probar en las gafas: que las manos coincidan con los mandos (si no, ajustar `gripToHand`/`palm` en
   `buildPlayerBody`: el puño mira a -Z del agarre y el índice queda arriba), que el cuello no tape la vista y
   que el Pip-Boy se vea al girar la muñeca.
2. Colocar el panel de `android/pipboy.cpp` sobre la pantalla del modelo del Pip-Boy (forma con
   `textures\pipboy3000\screen.dds`), en vez de en la pose de agarre.
3. Las piernas están quietas (reposo): animarlas al andar.
## Sonido (src/audio y android/audio_android.cpp)

- `decode`: WAV (PCM e IMA ADPCM) propio; OGG con stb_vorbis y MP3 con dr_mp3 (dominio público). La música se
  decodifica por trozos en el hilo principal (`Mixer::pumpMusic`), nunca en el hilo de audio.
- `Mixer`: hasta 64 voces, sonido 3D respecto a la cabeza (panorama de igual potencia, retardo interaural de
  hasta 0,66 ms, paso bajo en el oído lejano y detrás), atenuación con la curva de SNDD o 1/distancia.
- `SoundWorld`: al quedar lista una celda, un hilo lee del ESM su espacio acústico (CELL XCAS -> ASPC SNAM), la
  música (XCMO -> MUSC FNAM, carpeta de `Data/Music`; sin ella, `music\dungeon`), los emisores (REFR de SOUN, y
  ACTI/LIGH/MSTT con SNAM) y los sonidos de las puertas (DOOR SNAM/ANAM), y los decodifica.
- SNDD (36 bytes en Fallout 3): distancia mínima ×5, máxima ×100, ajuste de frecuencia (%), indicadores
  (0x10 bucle, 0x40 2D, 0x01 frecuencia al azar, 0x02 suena al azar), atenuación fija en centésimas de dB y
  5 puntos de la curva. FNAM es relativo a `Data\Sound` y puede ser una carpeta (se elige un fichero al azar).
- Validado en el PC con datos sintéticos; falta probarlo con los datos de verdad:
  `f3info soundcheck "<Data>/Fallout - Sound.bsa"` y `f3info sound <Data> Vault101d mezcla.wav`.
- Pendiente: pasos, voces del diálogo (`Fallout - Voices.bsa` ya se abre), reverberación según el espacio
  acústico, radio del Pip-Boy, sonidos al azar con posición al azar (indicador 0x08) y horas de inicio y fin.
