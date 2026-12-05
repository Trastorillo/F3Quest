# Siguiente paso: animar a los personajes en las gafas

Nota para quien continúe el proyecto (diciembre de 2026). El README.md explica qué es F3Quest, cómo se compila
y cómo se prepara en las Quest. Léelo primero.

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
- las puertas, que se abren con el gatillo derecho o con A, y las que cambian de celda;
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

Hay algo que aún no se ha comprobado en las gafas: si el pelo y el Pip-Boy quedan bien colocados. El pelo va en el
espacio de la malla de la cabeza; el Pip-Boy, en el antebrazo izquierdo.

## Después de esto (por orden de interés)

1. Criaturas (ACRE / CREA): montaje hecho en `ActorBuilder::buildCreature` (esqueleto MODL, piezas NIFZ,
   reposo `mtidle.kf` de su carpeta). Falta comprobarlas en las gafas y revisar las que fallen con
   `f3info creatures <Data>`.
2. Caras con FaceGen. Ahora todos tienen la cara por defecto de la raza.
3. ~~Colisión con los personajes~~ (hecho: un cilindro por NPC, `f3info walk` lo comprueba).
4. Exteriores (mundo, terreno, LOD).
5. Menú del Pip-Boy. Hay un prototipo en `android/pipboy.cpp` (Y abre y cierra, X cambia de pestaña). El panel va pegado a la pose de agarre de la mano izquierda y **todavía no está bien colocado**: se colocará sobre el modelo del Pip-Boy cuando el jugador tenga cuerpo.
6. Sonido: hecho lo básico (ver abajo).

## En pausa: cuerpo del jugador, salto y colisión con personajes (rama claude/cuerpo-salto)

Aprobado por Trasto el 5 de diciembre de 2026. Aún no hay código: solo está estudiado y planificado.

Lo que ya se sabe:

- La colisión con NPC y criaturas existe (`CollisionWorld::setActors`/`pushOut`), pero con un cilindro fijo
  (`kActorRadius` 20, `kActorHeight` 128, por la escala): una cucaracha y un behemoth tienen el mismo. En el
  exterior, `ExteriorView::move` solo mira los personajes de la celda del jugador, no los de las 8 vecinas.
- `Fallout3.esm` no trae `fJumpHeightMin` (el valor por defecto está en el ejecutable; se usará 64 unidades,
  ~0,9 m). Gravedad del motor: 1400 u/s² (`collision.cpp` y `ExteriorView::kGravity`).
- El NPC_ `Player` (00000007) usa `Characters\_Male\Skeleton.NIF`, raza 0x19 y lleva `PipBoy` (00015038,
  `PipBoy3000\PipBoyArm.NIF`, cuelga del antebrazo izquierdo) y `PipBoyGlove` (00025B83). Sin ropa: el mono es
  `VaultSuit101` (0000431E, `Armor\VaultSuit\M\Outfit.NIF`). Existen también `lefthand1st.nif`/`righthand1st.nif`.

Plan:

1. **Colisión.** En `setActors`, cilindro según la caja del modelo (radio ≈ 0,25·(ancho+fondo), alto = Z máx.,
   por la escala, con límites). Método público para empujar solo contra personajes y llamarlo en
   `ExteriorView::move` con las celdas vecinas. Comprobar con `f3info walk`.
2. **Salto.** Stick derecho hacia arriba (|y| > 0,75 y |x| < 0,5, con enganche). Velocidad inicial
   √(2·g·64). En `CollisionWorld::move` y `ExteriorView::move` no pegar al suelo mientras `velZ > 0`; techo:
   rayo hacia arriba (triángulo no pared más bajo por encima de la cabeza) que anula la subida. `move` ya
   devuelve si pisa suelo: guardarlo en `App` y saltar solo desde el suelo. Añadir la prueba a `f3info walk`.
3. **Cuerpo.** Nuevo `src/world/player_body.{h,cpp}` (para poder probarlo en el PC):
   - montar con `ActorBuilder::build` el NPC_ Player más `VaultSuit101`; no pintar las formas cuyo peso va
     sobre todo al hueso de la cabeza (cabeza, ojos, pelo);
   - cuerpo bajo la cabeza, un poco hacia atrás (~9 cm), girando con la cabeza con zona muerta; pies a
     min(suelo, ojos − altura de los ojos del modelo);
   - IK de dos huesos por brazo (UpperArm, Forearm, Hand; polo abajo, afuera y atrás); giro del antebrazo según
     el de la mano para que el Pip-Boy siga a la muñeca; orientación de la mano = pose de agarre · calibración
     sacada del esqueleto (dirección muñeca→Finger1 = −Z del mando, pulgar = +Y); el centro de la palma en el
     origen del agarre. Recalcular los hijos con sus transformaciones locales del reposo.
   - `f3info body <Data>`: pose con mandos de prueba, errores de la IK y PNG con `renderPreview`.
4. **Gafas.** En main.cpp, sacar la subida de formas y texturas y el pintado de una forma a funciones para
   reutilizarlas con el cuerpo; pintarlo dentro y fuera (luz del exterior con un accesor en `ExteriorView`;
   dentro, las luces de la celda más cercanas). Stick izquierdo pulsado: mostrar u ocultar el cuerpo.
   Después, recolocar el panel de `pipboy.cpp` sobre el modelo del Pip-Boy.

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
