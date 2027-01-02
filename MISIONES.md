# Misiones: repaso frente al original

Repaso del 24-12-2026 en la rama `claude/misiones-decomp-9b2a60` (sale de `claude/version-0.9`). Dos fuentes: los guiones,
diálogos y paquetes del propio ESM, y el decomp (https://github.com/momusdigital/f3_decomp), solo para consultar, sin
copiar código. Todo se ha probado en el PC; **nada en las gafas**.

Estados: **bien** (nunca falló), **arreglada** (fallaba y ya no), **con fallo**, **dudosa**, **sin revisar**.

## Cómo se comprueba

- `f3info recorridos <Fallout3.esm> <salida.f3q> tools/recorridos.txt [filtro] [--guardar] [--detalle]`: recorre cada
  misión por una de sus salidas (hablar, usar, matar, dar, esperar...) y comprueba etapas, objetivos, puertas, karma y
  dinero. 106 recorridos, todos bien. Con `--guardar`, guarda y carga a cada paso: bien, salvo la batalla de naves de
  Zeta, que se pierde porque guardar tras cada disparo la alarga. `--salida <partida>` guarda al acabar bien.
- `f3info partida <esm> 4000 --hasta MS16` (hombre y con `--mujer`): 0 funciones sin hacer, mismas etapas que antes.
- `f3info partida ... --mision MQ01,...`: el piloto, de la salida del Refugio al final (llega a `DLC03BS1`).
- `f3info misiones <Fallout3.esm> <salida.f3q> [--detalle]`: reglas sueltas del motor de misiones (40 comprobaciones).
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
| MQ04 | 00014E8A | arreglada | Piloto y 6 recorridos: los cuatro juegos (Timmy, el matrimonio, la lámpara, el cuchillo), el patín, separar a los Rockwell hablando con Janet o con la ropa del sótano, y la salida de emergencia (la opción de la terminal, puesta a mano). La lámpara nunca caía; Janet se quedaba en el sótano si el jugador subía antes que ella, y no discutían | La lámpara cayendo; el robot (el horno, en `red tres betty <Data> pelea`) |
| MQ05 | 00014E8B | bien | Piloto (200) | Interfono de la Ciudadela; otros caminos |
| MQ06 | 00014E8C | bien | Piloto (200), entrando con la ventaja Child at Heart | Entrar habiendo hecho MQ07 |
| MQ07 | 00014E8D | arreglada | 3 recorridos: comprarlos, el plan de Squirrel, a tiros (el piloto no la recorre). El plan se atascaba en la etapa 40 | Crimson aparece de golpe junto a Forty; en el original baja andando por la casa |
| MQ08 | 00014E8E | arreglada | Piloto (200). Fawkes no hablaba por el interfono | Oír a Fawkes por el interfono |
| MQ09 | 00014E8F | bien | Piloto (200) | |
| MQ11 | 00014E91 | bien | Piloto, hasta el código y el final. Las teclas no se alcanzaban con la mirada (1.1) | Los finales con otra elección no se han repetido (ver JUEGO_COMPLETO.md) |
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
| MS11 | 00014E9E | arreglada | Desarmar; volar; delatar a Burke (mata a Simms). Burke no se levantaba a disparar. A la bomba no se llegaba desde ningún lado (1.1) | La escena del bar, y la bomba en las gafas |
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
| DLC04MQ01, MQ02 | arreglada | recorridos, también guardando y cargando | el viaje en barco no se ve (escena de cámara sin hacer) |
| DLC04MQ03 | bien | recorrido, también guardando y cargando | verla en las gafas |
| DLC04MQ04, MQ05a, MQ05b | arreglada | recorridos de las dos ramas, también guardando y cargando | verla en las gafas |
| Volver en barco al Yermo y regresar | bien | recorrido, también guardando y cargando | sin escena, unos segundos en negro |
| DLC04MQPQ | sin revisar | | solo despide a Desmond al acabar |
| DLC04FF01, FF02 (dos finales), FF03, FF06 | bien | recorridos, también guardando y cargando | verla en las gafas |
| DLC04FF04 | arreglada | recorrido, también guardando y cargando | el tiro al blanco y el escondite, en las gafas |
| DLC04FF05 | bien | recorridos, hasta escapar del búnker (100) | verla en las gafas |
| DLC05MZ1 (abducción, pelea fingida, sala de máquinas) | arreglada | recorridos; con Somah viva y muerta, también guardando y cargando | el rayo ya sube al jugador y en la mesa ve tumbado: verlo en las gafas |
| DLC05MZ2 (tres generadores, paseo espacial) | bien | recorridos, también guardando y cargando | la levitación |
| DLC05MZ3 (laboratorios, rayo de la muerte, puente, batalla) | arreglada | recorridos, también guardando y cargando | verla en las gafas |
| DLC05Post (volver al Yermo y a la nave) | bien | recorrido, también guardando y cargando | verla en las gafas |
| DLC05Asm (robots), DLC05HQ (hangar), DLC05ExLab (tiro) | arreglada | recorridos | las tres se paraban a medias. En la de tiro, solo empezar y fallar, no ganar la ventaja |
| DLC05CoreScene, DLC05FF01, DLC05SamuraiScenes | bien | recorridos, también guardando y cargando | la caída de la vagoneta |

Arreglado en Point Lookout, como reglas generales:

- Una función sobre una variable de referencia vacía caía en quien corre el guion: Kenny desactivaba al jugador.
- `GetDestructionStage` solo daba 0 o 1; ahora da la fase de daño. Sin ella no morían el jefe final ni los reactores de Zeta.
- El gas no prendía, y no saltaban las trampas ni los disparadores que llevan modelo en vez de caja.
- Los personajes tomaban puertas que solo abre un guion (Desmond, por la escotilla de salida) y daban rodeos por puertas desactivadas.

Los personajes también hacen saltar las trampas con modelo desde la 1.3 (`f3info trampas <Data>`).

Dudas, sin tocar: dos torretas del montaje de robots de Zeta
(`RAsmTurretC1` y `C2`) no atacan, porque sus datos dicen agresividad 0, y hay que romperlas para abrir la puerta; a Somah
se la puede matar sin querer en la pelea fingida.

## Sin objetivos en el Pip-Boy

| ID | Estado | Cómo se comprobó | Falta |
|---|---|---|---|
| FreeformMegaton | bien | recorrido: las tres fugas, cobrar, vender piezas | |
| FreeformDC | bien | recorrido: Falls Church, rescatar al iniciado | las placas y los libros |
| HD01 | bien | recorrido: poner un tema | verlo |
| FollowersHireJericho, FollowersHireCharon | bien | recorridos: contratarlos y que sigan; Charon ajusta cuentas | sus órdenes en las gafas |
| FFERepeatA y B, FFEUniqueA y B (encuentros al azar) | bien | las 78 etapas, una a una: aparece quien toca y no falla ninguna función | su final, y el dado de cada zona |

## Sin revisar


- Los `Freeform*` sin etapas (Tenpenny, Big Town, Andale, Underworld...), `HD02`, contratar a los demás compañeros y lo que
  dice la tabla de los DLC.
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
18. El guion de una etapa usaba las variables de la misión como suyas, y las pisaba (solo pasa en los DLC).
19. `GetRandomPercent` daba el mismo número 15 s: varios dados seguidos salían iguales. Ahora solo en los paquetes.
20. `IsAnimPlaying` no veía el reposo en bucle con el que se carga un objeto.

Paquetes:
21. La frase al empezar, acabar o cambiar (219 paquetes) no se decía, ni corría su guion.
22. El de usar un mueble que tiene que llegar o acabar se dejaba a medias en los repasos.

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
| `GetAnimAction`, `SetActorAlpha`, `TriggerHitShader`, `SetWeaponHealthPerc`, `AddItemToLeveledList`, `RemapWaterType` | Solo DLC | Efectos y detalles; ningún recorrido se para por ellas |
| `SetScale` en personajes | Zeta, un encuentro al azar | Una criatura no crece |
| `AddScriptPackage` al jugador | Abducción, paseo espacial y vagoneta de Zeta | La vista va con la cámara de la animación (`f3info sonda`, sentado y de pie), sigue al cargar y se para en la pausa; por ver en las gafas |

## Lo que dice el decomp de tres dudas (25-12-2026)

Consultado, sin copiar nada. Lo de las trampas está cambiado en la 1.3; lo demás, no.

- **Trampas: sí las pisan todos.** `TESTrapListener::contactPointAddedCallback` da por bueno el contacto de cualquiera
  que cumpla `IsActor()`, no solo del jugador. Aquí, igual desde la 1.3: con `f3info trampas <Data> celdas`, de 124 trampas en interiores solo
  salta sola el cepo del Museo de Historia que el juego pone debajo de un necrófago.
- **Cruzar una puerta la activa.** `HighProcess::FadeUpdate` desvanece al personaje y luego llama a `Activate` de la
  puerta con él, así que corre el guion de la puerta. Aquí, no.
- **Atajar por dentro de una casa: no sale de ese buscador.** `TeleportDoorSearch` mira si ya se está en la zona de
  destino antes de probar puertas: con origen y destino en la misma, no cruza ninguna. No se ha encontrado quién lo llama,
  así que no se descarta otro camino.
- **`SetScale` sí vale en personajes**: entre 0,01 y 10, y rehace su cuerpo físico.

## Dudas y diferencias que no se han tocado

No se dan por error: no se pueden confirmar, son grandes, o cambian la forma de jugar.

- **Cruzar puertas andando.** En el original, un personaje que cruza una puerta corre el guion de esa puerta. Aquí, no.
  En Paradise Falls no se nota porque el jugador la usa después. Hacerlo puede dejar gente atascada en otras.
- **Bajar de un balcón por dentro de la casa.** El original busca caminos que cruzan puertas aunque el destino esté en la
  misma zona. Aquí, el personaje espera 8 s y aparece allí. Afecta a MQ07, CG02 y el Mister López.
- `ModDisposition` hacia alguien concreto, `SetFactionReaction`, `StartCombat` en mitad de una charla.
- `DisablePlayerControls` sin parámetros; `ResetHealth` también cura miembros; `Resurrect`.
- `GetEquipped`, `AddItem` y `RemoveItem` con listas; `GetLocked` de una cerradura rota; `SetScale` en personajes.
- En los paquetes, el dado vale lo mismo para toda la lista de un personaje; en el original, uno por condición.
- Una función que necesita una referencia y no la tiene corta allí el resto del guion.
- Los efectos con guion de los hechizos de base de las criaturas no corren.
- «Tiene que llegar» solo se respeta en los viajes y al usar un mueble, no en patrullas ni charlas.

Parecen fallos y son del original: el marcador de MQ08 que nunca se ve; el objetivo 40 de MQ06 que se queda pendiente;
matar a Mabel a mano no cuenta (MQ04); Crimson no baja hasta que se entra en casa de Eulogy; hablar con Squirrel con un
esclavista cerca echa a perder el plan (MQ07).

Etapas que no pone nadie, seguramente cortadas: MQ01 0, 52, 146; MQ04 32; MQ05 2; MQ07 150; MQ08, MQ09 y MQ11 10; MQ11 2,
200; MQA 200; MS01 255; MS02 210; MS03 2, 105, 200; MS16 230; MS17 20, 40; CG01 60; CG04 80, 100.

## Fallos de las pruebas, ya de antes

Con la partida de salida, estos cuatro salen mal igual con la versión de partida (2ddebe5), así que no son de este repaso:
en `companeros`, contratar a Tinker Joe; en `sistemas`, el menú al subir de nivel y las dos de esperar horas.
