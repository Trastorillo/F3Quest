# Principio del juego (Refugio 101): lo averiguado y lo que sigue

Estado del 9 de diciembre de 2026. Fases 1 (lectores), 2 (intérprete) y 3 (mundo y CG00 entera) hechas: en el PC
`f3info partida` llega al final de CG00, y en las gafas hay partida nueva con voces, subtítulos y elección de sexo
(pendiente de probar). Todo se ha medido con `f3info` sobre el
Fallout3.esm del usuario. Aquí no se copia nada del juego: solo identificadores y recuentos.

## Secuencia

Todos los marcadores de inicio están en la celda **Vault101d**, que ya se pinta en las gafas. Para comprobarlo:
`f3info usos <esm> CG00PlayerStartMarker ...`.

| Misión | Nombre | Etapas | INFO | Qué pasa |
|---|---|---|---|---|
| CG00 | (nacimiento) | 20 | 60 | `SetInCharGen`, MoveTo de los NPC y del jugador, elección de sexo (`ShowMessage`), editor de cara (`ShowRaceMenu`). Al final hace `SetStage CG01 0` |
| CG01 | Baby Steps | 20 | 20 | Vídeo "1 year later.bik", `SetPCToddler`. Encadena con CG02 0 |
| CG02 | Growing Up Fast | 31 | 343 | Cumpleaños. Vídeo "9 years later.bik", `AgeRace`. Encadena con CG03 0 |
| CG03 | Future Imperfect | 19 | 318 | G.O.A.T. Vídeo "6 years later.bik", 10 preguntas con `ShowMessage` y botones, habilidades destacadas |
| CG04 | Escape! | 36 | 465 | Vídeo "3 years later.bik", huida con combate y guardias. `Vault101ExitScript` en la puerta: último cambio del personaje (`SetSPECIALPoints`, `SetTagSkills`, `ShowRaceMenu`). Termina con `StartQuest MS16` y `SetInCharGen 0` |
| CGTutorial | | 28 | 0 | Es la única que empieza activa. Muestra los mensajes de tutorial |

Nadie hace `StartQuest CG00`: la arranca el motor en la partida nueva. Su bloque `MenuMode` pone la etapa 0, y esa
etapa coloca al jugador. Nuestro arranque de partida nueva tendrá que hacer `StartQuest CG00` y `SetStage CG00 0`.

Voces: `sound\voice\fallout3.esm\<tipo de voz>\<misión>_<tema>_<formID de la INFO>_<n>.ogg`, con su `.lip`, dentro de
Fallout - Voices.bsa. Hay 2538 ficheros de CG00 a CG04. Lo más robusto es buscar por el final `_<formID>_<n>.ogg`.

## Inventario

Orden: `f3info opcount <esm> CG00 CG01 CG02 CG03 CG04 CGTutorial --celdas Vault101`

- 154 etapas, 1206 INFO y 1515 frases.
- 770 guiones con 47,9 KB de bytecode:
  - de etapa y de resultado de diálogo;
  - 80 de objetos de las celdas Vault101*.
- **142 funciones distintas**: 132 salen en guiones y 28 en condiciones.
- Las más usadas son:
  - en condiciones: GetIsID (1347), GetStage/SetStage, GetQuestVariable, GetPCIsSex, GetInFaction y GetStageDone;
  - en guiones: EvaluatePackage, SayTo, ShowMessage, Look, GetAV/SetAV, PlayGroup, GetSecondsPassed, Activate,
    Enable/Disable, AddItem, SetObjective*, MoveTo, AddScriptPackage y StartCombat/StopCombat.
- Bloques: GameMode, SayToDone, OnActivate, OnTriggerEnter, OnDeath, MenuMode, OnHit, OnLoad, OnPackageDone y otros.

## Lo que hay en el código (rama claude/project-thread-udgvpe)

- `src/script/script_data.*` lee SCPT y los guiones incrustados: SCHR, SCDA, SCTX, SLSD/SCVR y SCRO/SCRV.
- `src/world/quest.*` lee QUST (etapas, entradas del diario, condiciones, objetivos), DIAL/INFO (respuestas, TCLT,
  guiones de inicio y de fin) y GLOB.
- `src/script/bytecode.*` recorre y desensambla el bytecode. El formato está explicado en la cabecera. Entiende los
  7480 guiones del ESM sin ningún error (`f3info scriptcheck`).
- `src/script/opcodes*` es la tabla propia de opcodes, con 270 nombres:
  - la mayoría sale de comparar el bytecode con el texto SCTX (`f3info opderive`);
  - los que solo aparecen en condiciones salen de la lista pública de funciones de condición del GECK
    (índice = opcode − 0x1000);
  - los tipos de bloque también están comprobados así.
- Órdenes de f3info en `tools/f3script.cpp`: `quests`, `quest <EDID> [fuente]`, `script`, `dialog`, `usos`,
  `opcount`, `opderive` y `scriptcheck`.
- Parámetros que no llevan etiqueta, y que el intérprete tendrá que decodificar con una tabla:
  - un u16 de valor de actor: GetAV, SetAV, ModAV, RestoreAV y SetPlayerTagSkill;
  - un u16 de sexo: SexChange;
  - un u16 de grupo de animación: PlayGroup;
  - una cadena con u16 de longitud: PlayBink;
  - ShowMessage lleva 6 bytes al final.
- En las expresiones, `Z` + u16 es una referencia usada como valor y `~` es el menos unario.

## Intérprete (fase 2, 9 de diciembre de 2026)

- `src/script/vm.cpp` ejecuta el bytecode:
  - pila de if/elseif/else/endif (los saltos del bytecode no se usan; 3 guiones del juego tienen un endif de más
    antes de un elseif y esa rama se salta);
  - `set` sobre locales, variables de otro guion (`ref.var`, `misión.var`) y globales;
  - expresiones en notación polaca inversa;
  - argumentos con etiqueta (`r`, `G`, `s/l/f`, `n`, `z`) y sin ella (código de 16 bits: valor de actor, sexo,
    grupo de animación; cadena en PlayBink);
  - condiciones CTDA agrupadas por OR.
- `src/script/quest_runtime.*` (`QuestRuntime`):
  - lleva qué misiones están activas, su etapa, las etapas hechas, sus variables y las globales;
  - `SetStage` ejecuta la primera entrada de la etapa cuyas condiciones se cumplen;
  - `tick` corre el GameMode de cada misión con su retardo (5 s por defecto);
  - `runObjectScript` ejecuta los bloques de los guiones de objeto (OnActivate...) con las variables de esa
    referencia.
  - Resuelve aquí las funciones de misión (GetStage, SetStage, StartQuest, GetQuestVariable, GetSecondsPassed,
    GetActionRef...). El resto se pasa a un `WorldHost`, que hará el juego.
- Pruebas en el PC:
  - `f3info vmcheck <esm>` ejecuta en seco los 7480 guiones (todos los bloques): 0 errores;
  - `f3info etapa <esm> CG00 0` ejecuta una etapa y escribe lo que haría en el mundo;
  - `f3info partida <esm> 120` simula la partida nueva. CG00 avanza sola por las etapas 0, 5, 6, 8, 9 y 10 (parto,
    pantalla negra, llanto) y se para en la 10. Para seguir hacen falta el guion del padre, sus paquetes de IA y
    `SayTo` / `SayToDone`, es decir, el mundo.

## Mundo y partida nueva (fase 3, 9 de diciembre de 2026)

- `src/world/game_world.*` (`GameWorld`, el `WorldHost` de verdad). No pinta ni suena: se lo pide a un `GameView`
  (las gafas o la consola).
  - Referencias: posición, celda, activada o no, guion de la base, sexo y tipo de voz (también de la plantilla),
    valores de actor (S.P.E.C.I.A.L. 5, salud y partes del cuerpo 100 si nadie los pone).
  - `MoveTo` (jugador y NPC, también a otra celda), `Enable`/`Disable`, `SexChange`, `Disable/EnablePlayerControls`,
    `PlaySound`, `Activate`, `AddScriptPackage` (solo se apunta), objetivos.
  - Consultas: `GetIsID`, `GetIsReference`, `GetInCell`, `GetInSameCell`, `GetDistance`, `GetIsSex`, `GetPCIsSex`,
    `GetIsVoiceType` (también con lista FLST), `IsTalking`, `GetButtonPressed`, `GetAV`...
  - GameMode de los guiones de objeto de la celda del jugador cada fotograma (con `GetSecondsPassed`), OnLoad al
    entrar en la celda.
  - Diálogo: `SayTo`/`Say` eligen la primera INFO del tema (en el orden del fichero) que cumple sus condiciones,
    sujeto = quien habla, objetivo = a quien habla, sin repetir las "di una vez". Guion de inicio, cada respuesta
    con su duración (la de la voz), guion de fin y el bloque `SayToDone <tema>` del que habla. Al acabar, si la
    INFO tiene opciones TCLT y habla con el jugador, se abre un menú con ellas.
  - `ShowMessage`: caja con botones si el MESG lo pide (DNAM 1), aviso si no. Mientras hay una caja o un menú
    abierto solo corren los bloques MenuMode.
  - Carteles con un botón "Continuar" en lugar de lo que aún no existe: `ShowRaceMenu` (editor de cara),
    `GetPlayerName`, `PlayBink` (el vídeo de los saltos de tiempo, con su nombre: "1 year later").
  - Lo que aún no se hace se apunta una vez en la traza (`unsupported()`).
- **Arreglo importante:** las INFO de cada tema salían desordenadas (se recorrían desde un `unordered_map`). Ahora
  van en el orden del fichero, que es el que decide qué frase se dice: Fallout3.esm no trae PNAM.
- `f3info partida <esm> [segundos] [paso] [--mujer]` usa el mundo, busca cada voz en `Fallout - Voices.bsa` y
  contesta solo los menús al cabo de 1 s. Resultado: **CG00 entera en ~110 s**: etapas 0, 5, 6, 8, 9, 10, 18, 20
  (elección de sexo), 22, 38, 40 (nombre), 42, 60 (editor de cara), 61, 62, 65, 80, 85, 90 y 100, que hace
  `SetStage CG01 0`. 17 frases, las 17 con su fichero de voz; con `--mujer` salen las frases de niña.
- **Paquetes de IA:** medido con `f3info partida`, CG00 llega al final sin ellos (`EvaluatePackage` y
  `AddScriptPackage` solo se apuntan). Los paquetes de CG00 son la coreografía visual (el parto, la cámara del
  bebé); quedan para después, junto con `PlayGroup`.
- En las gafas (`android/game_vr.*`, `android/vr_text.*`):
  - opción "Partida nueva" en el lanzador (activada por defecto): carga Vault101d, lee misiones y diálogos en un
    hilo y, con la celda en la GPU, hace `StartQuest CG00` y su MenuMode (etapa 0);
  - `GameWorld::tick` cada fotograma; `MoveTo` del jugador lo pone en el marcador (o cambia de celda), el de un NPC
    mueve su colocación; `Disable` lo esconde y deja de chocar;
  - subtítulos abajo, con el nombre de quien habla; la voz OGG suena en la posición del NPC (`f3a::voice`);
  - cajas de mensaje y menús delante de la cabeza: el stick elige, A o el gatillo aceptan (y no abren puertas);
  - mientras dura CG00 con los controles desactivados, el stick no anda (girar sí);
  - la tipografía de 5×7 del Pip-Boy pasa a `vr_text` (con `'`, `"`, `;`, `=`, `*`, `&`, `#`).
- Pendiente en las gafas: los efectos de imagen (`ApplyImageSpaceModifier`: pantalla en negro al principio,
  fundido en blanco), la sangre en pantalla, la postura del bebé (el jugador está de pie junto a la cama), las
  animaciones (`PlayGroup`, paquetes) y la postura del bebé.
- Los NPC desactivados al empezar se cargan ocultos (47 en Vault101d: unos 580.000 triángulos en total en vez de
  204.000) y `Enable` los muestra; los demás objetos desactivados siguen sin cargarse.
- Después de CG00 sigue CG01 (cartel "1 year later" y `SetPCToddler`): ahí ya hacen falta paquetes de IA.

## Siguiente paso (donde se pausó)

1. ~~**Intérprete.**~~ Hecho (ver arriba). Lo que se planeó: escribir `src/script/vm.cpp`. Hace:
   - pila de if, elseif, else y endif;
   - `set` sobre variables locales, de otro guion o globales;
   - expresiones en notación polaca inversa;
   - argumentos con su tabla de tipos;
   - condiciones CTDA agrupadas por OR.
2. ~~**`quest_runtime`.**~~ Hecho. Guarda el estado de cada misión: si está activa, su etapa, las etapas hechas y sus variables.
   `SetStage` ejecuta las entradas de la etapa cuyas condiciones se cumplan. En cada tick corre el GameMode de los
   guiones de misión, respetando su retardo (5 s por defecto). Lo demás se pasa a un `WorldHost`.
3. ~~**`f3info etapa <esm> <misión> <n>`.**~~ Hecho, también `f3info partida` y `f3info vmcheck`. Ejecuta en seco e imprime lo que se haría. Después, `f3info partida` para
   simular la partida nueva desde CG00.
4. ~~**Arranque de partida nueva en las gafas.**~~ Hecho (ver "Mundo y partida nueva"): diálogo en VR con
   subtítulos, voz y opciones TCLT; Enable/Disable y MoveTo. Falta probarlo en las gafas.
5. **Siguiente:** efectos de imagen de CG00 (negro y fundidos), paquetes de IA y `PlayGroup` para la coreografía,
   y seguir con CG01 (bebé que anda: `SetPCToddler`, escala 0,4).

## Lo más difícil

- **Paquetes de IA (PACK).** AddScriptPackage y EvaluatePackage aparecen más de 120 veces y mueven toda la
  coreografía de las escenas.
- **El combate de la huida** (CG04): StartCombat, guardias y cucarachas.
- **La creación de personaje:**
  - editor de cara FaceGen (`ShowRaceMenu`);
  - libro S.P.E.C.I.A.L.;
  - G.O.A.T. y habilidades destacadas.
- **Los vídeos Bink de los saltos de tiempo.** No hay decodificador libre sencillo. La alternativa es un cartel con
  el texto.
- **Las conversaciones encadenadas** con SayTo/SayToDone y GetIsID para elegir quién habla.
