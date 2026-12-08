# Principio del juego (Refugio 101): lo averiguado y lo que sigue

Estado del 7 de diciembre de 2026. Fase 1 (lectores) y fase 2 (intérprete) hechas; falta enganchar el mundo. Todo se ha medido con `f3info` sobre el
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

## Conectado al juego (fase 3, 9 de diciembre de 2026)

- Lanzador: botón **"Partida nueva (desde el nacimiento, con guiones)"**. Carga Vault101d, lee las misiones
  (QuestDb, menos de 1 s), hace `newGame()`, `StartQuest CG00` y su MenuMode (etapa 0), y en cada fotograma corre
  las misiones (`updateScripts` en android/main.cpp).
- Las referencias desactivadas al empezar ya no se tiran: se cargan ocultas (`Placement::disabled`, con su padre
  XESP), para que `Enable` las muestre. En Vault101d son 47 personajes.
- El mundo de los guiones (`ScriptGame` en android/main.cpp) hace:
  - Enable / Disable / GetDisabled, siguiendo los padres de activación;
  - MoveTo (del jugador, en la celda o a otra celda; y de personajes de la celda, con su colisión);
  - Activate, SetOpenState y GetOpenState de puertas (con animación);
  - PlaySound y PlaySound3D;
  - GetInCell, GetInSameCell, GetDistance, GetIsID, GetIsReference y GetPos.
  - Al usar una puerta cuya base tiene guion con OnActivate, decide el guion. La puerta-engranaje dice entonces
    "se abre desde otro sitio", como en el juego.
  - DisablePlayerControls se apunta pero no bloquea el movimiento: sin diálogo ni IA, nadie lo devolvería.
  - Lo demás se apunta en el registro (`guion: X (aún no se hace)`).
- `f3info partidavista <Data> 25 v.png` hace lo mismo en el PC sobre Vault101d y pinta lo que ve el jugador: la
  sala del parto, a la altura del bebé, con un personaje de pie al lado.

## Diálogo (fase 4, 9 de diciembre de 2026)

- **Orden de las INFO.** En Fallout3.esm no traen PNAM: el orden en que se evalúan es el del fichero. QuestDb las
  guardaba recorriendo un `unordered_map` y salían desordenadas; ahora siguen el orden del ESM.
- **QuestRuntime** lleva el diálogo:
  - `Say` y `SayTo` eligen la primera INFO del tema que cumple tres cosas: sus condiciones pasan (sujeto: el que
    habla; objetivo: a quien habla), su misión está activa y no es una "di una vez" ya dicha.
  - Las INFO aleatorias seguidas forman un grupo y se elige una al azar.
  - Al elegirla se corre su guion de inicio. Sus respuestas se dicen una tras otra (`onLine` devuelve cuánto dura
    cada una; sin voz, lo que se tarda en leerla).
  - Al terminar se corre su guion de fin y el bloque `SayToDone <tema>` del que habla.
  - Funciones de condición nuevas: GetIsVoiceType (VTCK de la base), GetIsSex, GetPCIsSex y SexChange.
  - `setActors()`: los actores con guion de la celda corren su GameMode en cada tick. Es lo que hace hablar a
    CG00DadREF y CG00MomREF: su `doTalk` lo ponen las etapas y los guiones de fin de las INFO.
- **En las gafas** (`ScriptGame` en android/main.cpp y android/subtitles.*):
  - Subtítulos en un panel flotante, por debajo de la vista, que sigue a la cabeza con retraso. Llevan el nombre
    del que habla (FULL de su base).
  - La voz sale de "Fallout - Voices.bsa": `sound\voice\fallout3.esm\<tipo de voz>\<misión>_<tema>_<INFO>_<n>.ogg`.
    Si el nombre va recortado, se busca el fichero de esa carpeta acabado en `_<INFO>_<n>.ogg`. Suena en la
    posición del que habla.
  - ShowMessage con botones (elegir sexo): el panel enseña el texto y las opciones. Se elige con el stick derecho
    arriba y abajo y se acepta con A o el gatillo; GetButtonPressed devuelve la elegida.
  - ShowRaceMenu y ShowNameMenu aún no tienen menú: se abren y se cierran enseguida (corre su MenuMode) y la
    escena sigue.
  - La tipografía 5×7 del Pip-Boy pasa a android/font5x7.* para que la usen los dos paneles; tiene también ' " ; *.
- **En el PC:** `f3info partida <esm> 120 0.05 [0 chico | 1 chica]` simula la escena del nacimiento entera. CG00 va
  de la etapa 0 a la 100 con las 17 frases de James y Catherine en orden (cambian según el sexo elegido). Después
  arranca CG01 (el primer cumpleaños), donde CG01DadSpeech aún no encuentra INFO porque el simulador no sabe en
  qué celda está nadie.
- **Pendiente del diálogo:**
  - conversaciones con el jugador (temas con opciones TCLT, StartConversation);
  - la voz se decodifica en el hilo principal (un tirón de unos ms por frase);
  - los labios (.lip) no se usan.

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
4. ~~**Arranque de partida nueva en las gafas.**~~ Hecho (fase 3), y también el diálogo con subtítulos y voz
   (fase 4). Falta probarlo en las gafas. Después vienen:
   - las opciones del jugador (TCLT) para las conversaciones de CG01 en adelante;
   - paquetes de IA (lo mínimo);
   - los menús de personaje (nombre, cara, S.P.E.C.I.A.L.).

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
