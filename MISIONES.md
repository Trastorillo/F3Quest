# Misiones: repaso frente al original

Repaso del 24-12-2026 en la rama `claude/misiones-decomp-9b2a60` (sale de `claude/version-0.9`). Dos fuentes: los guiones,
diálogos y paquetes del propio ESM, y el decomp (https://github.com/momusdigital/f3_decomp), solo para consultar, sin
copiar código. Todo se ha probado en el PC; **nada en las gafas**.

Estados: **bien** (nunca falló), **arreglada** (fallaba y ya no), **con fallo**, **dudosa**, **sin revisar**.

## Cómo se comprueba

- `f3info recorridos <Fallout3.esm> <salida.f3q> tools/recorridos.txt [filtro] [--guardar] [--detalle]`: recorre cada
  misión por una de sus salidas (hablar, usar, matar, dar, esperar...) y comprueba etapas, objetivos, puertas, karma y
  dinero. 59 recorridos, todos bien. Con `--guardar`, guarda y carga a cada paso: también bien los 59.
- `f3info partida <esm> 4000 --hasta MS16` (hombre y con `--mujer`): 0 funciones sin hacer, mismas etapas que antes.
- `f3info partida ... --mision MQ01,...`: el piloto, de la salida del Refugio al final (llega a `DLC03BS1`).
- `f3info misiones`: reglas sueltas del motor de misiones (40 comprobaciones).
- La partida de salida es la de JUEGO_COMPLETO.md (`--hasta MS16 --guardar 1575`).

Los recorridos se teletransportan, no pelean y ponen a mano lo que haría falta conseguir. Prueban la dinámica de la
misión, no que se pueda llegar andando ni que el combate esté equilibrado. Tampoco oyen voces ni ven animaciones.

## Misión principal

«Piloto» es la partida entera; «recorridos» son las salidas de `tools/recorridos.txt`.

| Misión | ID | Estado | Cómo se comprobó | Falta por ver |
|---|---|---|---|---|
| CG00 | 0001F388 | bien | Piloto, hombre y mujer, hasta la etapa 100 | |
| CG01 | 00014E83 | bien | Piloto, hasta 100 | |
| CG02 | 00014E84 | arreglada | Piloto, hasta 100. El Overseer no se iba de la fiesta | Que se le vea irse; al final aparece de golpe en su salida |
| CG03 | 00014E85 | bien | Piloto, hasta 100 | |
| CG04 | 00014E86 | bien | Piloto, hasta 200 | |
| CGTutorial | 00059C85 | bien | Piloto, hasta 100 | Los avisos que dependen del mando |
| MQ01 | 00014E87 | bien | Piloto (175). Recorrido: muere Three Dog antes de hablar (250 y arranca MQSearch) | |
| MQ02 | 00014E88 | arreglada | 4 recorridos (el piloto no la recorre): normal, antena ya cogida, laboratorio ya visitado, muere Three Dog a medias. La antena se cogía sola y la radio no se sintonizaba | Que la radio cambie sola al poner la antena |
| MQ03 | 00014E89 | bien | Piloto y recorrido de Rivet City al Refugio 112 (200) | |
| MQ04 | 00014E8A | arreglada | Piloto y 3 recorridos: los cuatro juegos (Timmy, el matrimonio, la lámpara, el cuchillo), el patín, y la salida de emergencia (la opción de la terminal, puesta a mano). La lámpara nunca caía | La lámpara cayendo; el horno y el robot |
| MQ05 | 00014E8B | bien | Piloto (200) | Interfono de la Ciudadela; otros caminos |
| MQ06 | 00014E8C | bien | Piloto (200), entrando con la ventaja Child at Heart | Entrar habiendo hecho MQ07 |
| MQ07 | 00014E8D | arreglada | 3 recorridos: comprarlos, el plan de Squirrel, a tiros (el piloto no la recorre). El plan se atascaba en la etapa 40 | Crimson aparece de golpe junto a Forty; en el original baja andando por la casa |
| MQ08 | 00014E8E | arreglada | Piloto (200). Fawkes no hablaba por el interfono | Oír a Fawkes por el interfono |
| MQ09 | 00014E8F | bien | Piloto (200) | |
| MQ11 | 00014E91 | bien | Piloto, hasta el código y el final | Los finales con otra elección no se han repetido (ver JUEGO_COMPLETO.md) |
| MQA | 00014E93 | bien | Piloto (100) | Usar el virus |
| MQSearch | 000872E6 | bien | Arranca al morir Three Dog | Acabarla |

MQ00, MQ10 y MQ12 no tienen contenido que se pueda jugar.

## Secundarias

MS07 no existe en el juego. PE y karma, con lo que da el propio recorrido.

| Misión | ID | Estado | Salidas recorridas | Falta por ver |
|---|---|---|---|---|
| MS01 | 00014E94 | bien | Rescatar a los dos y enseñarles (300 PE, +300) | Que mueran (180, 250) |
| MS02 | 00014E95 | arreglada | Retirar a los dos (+200, 600 chapas); matarlos (400 chapas) | |
| MS03 | 00014E96 | arreglada | La guía entera con extras; convencerla de dejarlo; muere Moira | Cada capítulo a fondo |
| MS04 | 00014E97 | arreglada | Lesko vivo (100); matar a la reina (60) | |
| MS05 | 00014E98 | arreglada | Vender a Sierra; a Ronald; muere Sierra. La visita guiada la atascaba | La visita con Sierra, andando |
| MS06 | 00014E99 | arreglada | Ayudar (100); traicionar (110). Hannibal no llegaba al monumento | Fracaso (200) |
| MS08 | 00014E9B | arreglada | Decírselo a Harkness; a Zimmer; mentir con la pieza. No empezaba | |
| MS09 | 00014E9C | bien | El acuerdo (100); muere uno (150) | |
| MS10 | 0002A274 | bien | Savia, ungüento, matarlo, fuego (sin PE, −200) | El brillo de Harold: `PlayMagicShaderVisuals` está vacía |
| MS11 | 00014E9E | arreglada | Desarmar; volar; delatar a Burke (mata a Simms). Burke no se levantaba a disparar | La escena del bar |
| MS12 | 00014E9F | arreglada | Echar a los gules (pagaba 1 chapa en vez de 700); abrirles la puerta; el interfono (era imposible) | Oír las voces por el interfono |
| MS13 | 00014EA0 | arreglada | Traer a cuatro; mueren; muere Grouse; el collar, cerca y lejos. El collar no hacía nada | |
| MS14 | 00014EA1 | arreglada | Cobrar; quedarse la armadura; muere Tenpenny | Cobrar por la otra vía (200) |
| MS15 | 00014EA2 | bien | El original; la copia | Hacerla con Sydney |
| MS16 | 00014EA3 | bien | Paces; matar al Overseer; convencer a Amata; sabotear; mueren los dos | Etapa 215 |
| MS17 | 00014EA4 | bien | El violín para Agatha; venderlo | |
| MS18 | 00014EA5 | bien | Sacar a los tres; mueren los tres | |

## DLC

Se comprueban con `f3info recorridos` (`tools/recorridos.txt`). La principal va igual con los cinco y sin ellos
(`F3_SIN_DLC=1`); sin ellos acaba en los créditos y con ellos sigue en `DLC03BS1`.

| ID | Estado | Cómo se comprobó | Falta |
|---|---|---|---|
| DLC01 (Anchorage) | arreglada | recorridos | verla en las gafas |
| DLC02 (The Pitt) | arreglada | recorridos | entrar sin disfraz; la emboscada de Reddup |
| DLC03BS1, BS2, BS3 (dos finales), WQ01-WQ03 | arreglada | recorridos, también guardando y cargando | vender sangre; `SetScale` sobre personajes |
| DLC04MQ01, MQ02 | arreglada | recorridos | guardando y cargando; el viaje en barco no se ve (escena de cámara sin hacer) |
| DLC04MQ03 | bien | recorrido | guardando y cargando |
| DLC04MQ04, MQ05a, MQ05b | arreglada | recorridos de las dos ramas | guardando y cargando; antes el jefe final no moría |
| DLC04MQPQ, volver en barco al Yermo | sin revisar | | |
| DLC04FF01, FF02 (dos finales), FF03, FF06 | bien | recorridos | guardando y cargando |
| DLC04FF04 | arreglada | recorrido | guardando y cargando; tiro al blanco y escondite |
| DLC04FF05 | a medias | recorrido hasta la segunda cinta (etapa 10) | de la etapa 30 al final |
| DLC05 (Zeta), todas | sin revisar | | |

Arreglado en Point Lookout, como reglas generales:

- Una función sobre una variable de referencia vacía caía en quien corre el guion: Kenny desactivaba al jugador.
- `GetDestructionStage` solo daba 0 o 1; ahora da la fase de daño. Sin ella no morían el jefe final ni los reactores de Zeta.
- El gas no prendía, y no saltaban las trampas ni los disparadores que llevan modelo en vez de caja.
- Los personajes tomaban puertas que solo abre un guion (Desmond, por la escotilla de salida) y daban rodeos por puertas desactivadas.

Dudas, sin tocar: coches, extintores y cajas eléctricas sin guion no arden ni explotan, aunque sus datos lo piden; los
personajes no hacen saltar las trampas con modelo.

## Sin revisar

- Las 18 misiones `FF*` (sin marcar), los `Freeform*`, `Followers*`, `HD01` y `HD02`.
- Encuentros al azar. Zeta entero (DLC05) y lo que dice la tabla de los DLC.
- En las secundarias: cambiar el orden, o hacer una parte antes de que la encarguen, solo se ha mirado donde lo dice la tabla.

## Lo que fallaba (reglas del motor)

Ninguno es un parche de una misión.

Estado de las misiones:
1. Completar o fallar una misión la paraba, y la fallida no contaba como completada.
2. `SetStage` a una etapa que no existe o de una misión acabada; `ResetQuest`; los objetivos.
3. Condiciones sobre el objetivo, la referencia enlazada o el rival en combate; enteras de otro guion sin truncar.
4. Guiones de cosas desactivadas y cada cuánto corren.

Hablar:
5. Temas que también son respuesta a otro (75), y frases cuyo dueño lo pone la misión, no salían.
6. Orden entre misiones de igual prioridad; frases de una vez al día; las charlas se deciden enteras al empezar.
7. Interfonos y activadores por los que habla un personaje. Se guarda en la partida.
8. `misión.variable` como parámetro se leía mal (unos 160 usos), y los números de los avisos (45 mensajes).
9. El botón de un aviso lo cogía cualquier guion. Ahora, solo el que lo enseñó.

Ir a los sitios:
10. Patrullas y visitas guiadas ni paraban ni acababan.
11. Paquetes que dicen solo la celda, sin marcador (135).
12. Viajes con la marca de «tiene que llegar» se dejaban a medias; lejos del jugador, van de puerta en puerta.
13. Quien no tenía camino se quedaba parado para siempre: el reloj de 8 s nunca llegaba.
14. No se levantaban de la silla si el paquete nuevo era en la misma.

Guiones:
15. `OnDeath` corría en mitad del guion que mata; ahora, cuando ese acaba.
16. Una cosa que se mueve por su animación pisa el disparador que la nombra.
17. Guion de los objetos puestos, también en los personajes. `PipboyRadio` no estaba hecha.

## Funciones vacías o de valor fijo

| Función | Quién la usa | Qué se nota |
|---|---|---|
| `PlayMagicShaderVisuals`, `StopMagicShaderVisuals` | MS10, Refugio 106, puertas de MQ11, desintegración | Falta el efecto; la misión sigue |
| `AddAchievement` | Fines de misión y cabezones | Nada: no hay logros |
| `AutoDisplayObjectives` | MQ04, CG01 | Nada visto: los objetivos salen por otra vía |
| `SetMinimalUse` | MS18 (panel del ascensor) | Por ver en las gafas |
| `ShowTutorialMenu` | CGTutorial 212 | No sale esa pantalla |
| `GetWeaponHealthPerc` = 100 | CGTutorial; arma del DLC05 | El aviso de reparar no salta |
| `IsPC1stPerson` = 1 | Panel final de MQ11 | Bien: siempre es primera persona |
| `IsWin32` = 1, `IsXBox`, `IsPS3` = 0 | CGTutorial | Salen los avisos de PC |
| `IsGoreDisabled` = 0 | Fuego | Bien |
| `GetAnimAction`, `SetActorAlpha`, `TriggerHitShader`, `SetActorsAI`, `SetWeaponHealthPerc`, `AddItemToLeveledList`, `RemapWaterType` | Solo DLC | **Sin revisar**: `SetActorsAI` está en las batallas de Anchorage |

## Dudas y diferencias que no se han tocado

No se dan por error: no se pueden confirmar, son grandes, o cambian la forma de jugar.

- **Cruzar puertas andando.** En el original, un personaje que cruza una puerta corre el guion de esa puerta. Aquí, no.
  En Paradise Falls no se nota porque el jugador la usa después. Hacerlo puede dejar gente atascada en otras.
- **Bajar de un balcón por dentro de la casa.** El original busca caminos que cruzan puertas aunque el destino esté en la
  misma zona. Aquí, el personaje espera 8 s y aparece allí. Afecta a MQ07, CG02 y el Mister López.
- `ModDisposition` hacia alguien concreto, `SetFactionReaction`, `StartCombat` en mitad de una charla.
- `DisablePlayerControls` sin parámetros; `ResetHealth` también cura miembros; `Resurrect`.
- `GetEquipped`, `AddItem` y `RemoveItem` con listas; `GetLocked` de una cerradura rota; `SetScale` en personajes.
- `GetRandomPercent` guarda su valor un rato en el original.
- Una función que necesita una referencia y no la tiene corta allí el resto del guion.
- Los efectos con guion de los hechizos de base de las criaturas no corren.
- «Tiene que llegar» solo se respeta en los viajes, no en patrullas ni charlas.

Parecen fallos y son del original: el marcador de MQ08 que nunca se ve; el objetivo 40 de MQ06 que se queda pendiente;
matar a Mabel a mano no cuenta (MQ04); Crimson no baja hasta que se entra en casa de Eulogy; hablar con Squirrel con un
esclavista cerca echa a perder el plan (MQ07).

Etapas que no pone nadie, seguramente cortadas: MQ01 0, 52, 146; MQ04 32; MQ05 2; MQ07 150; MQ08, MQ09 y MQ11 10; MQ11 2,
200; MQA 200; MS01 255; MS02 210; MS03 2, 105, 200; MS16 230; MS17 20, 40; CG01 60; CG04 80, 100.

## Fallos de las pruebas, ya de antes

Con la partida de salida, estos cuatro salen mal igual con la versión de partida (2ddebe5), así que no son de este repaso:
en `companeros`, contratar a Tinker Joe; en `sistemas`, el menú al subir de nivel y las dos de esperar horas.
