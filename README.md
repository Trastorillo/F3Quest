# F3Quest

Motor libre para jugar en VR, en Meta Quest 3, 3S y 2 (standalone, OpenXR), con **tu propia copia de Fallout 3 para PC**.

[Descargar F3quest.apk](https://github.com/Trastorillo/F3Quest/releases/latest/download/F3quest.apk) · [Versiones anteriores](https://github.com/Trastorillo/F3Quest/releases) · [Controles](#controles) · [Cooperativo](COOPERATIVO.md)

## Instalar o actualizar en Quest 3 y Quest 2

**Si ya juegas**, instala el APK encima del anterior. **Desinstalar borra las partidas locales.**
Conserva los DLC que usaste y guarda en otra ranura si quieres poder volver a una versión anterior.

1. Activa el modo desarrollador desde Meta Horizon. Conecta las gafas al PC por USB y acepta la depuración en las gafas.
2. Instala `F3quest.apk` con SideQuest o ejecuta `adb install -r F3quest.apk` en la carpeta de la descarga.
3. La primera vez, copia la carpeta `Data` de Fallout 3 para PC a `Download/Fallout3/Data` en las gafas. El APK no incluye el juego.
4. Abre **F3Quest** en **Orígenes desconocidos**. Pulsa **Choose the Data folder**, selecciona la carpeta y concede acceso.
5. Cuando veas **Data ready**, pulsa **Play**. Elige **New** para empezar o **Continue** para seguir jugando. Puedes cambiar de carpeta en **Settings > Data**.

Si falta algún archivo, comprueba los nombres en `Data`.

| Contenido | Archivos |
|---|---|
| Imprescindible | `Fallout3.esm`, `Fallout - Meshes.bsa`, `Fallout - Textures.bsa`, `Fallout - Misc.bsa` |
| Sonido y voces | `Fallout - Sound.bsa`, `Fallout - Voices.bsa`, `Fallout - MenuVoices.bsa` |
| Música y vídeos | Carpetas `Music` y `Video` |
| DLC opcionales | El archivo `.esm` y los archivos BSA de cada expansión que tengas |

## Estado de la versión 4.2

- **Contenedores.** Cada lado se filtra por tipo con los gatillos: armas, ropa, medicinas, varios y munición. De los montones de más de cinco se elige cuántos pasar, como en el original.
- **Comercio.** Lo que compras y lo que vendes se junta en un trato, que se acepta con `Y` y se paga por la diferencia. De visita en la partida de un amigo, los dos necesitan la 4.2.
- **The Local Flavor.** El asalto de la mansión de Point Lookout se puede terminar: las paredes y los suelos que se rompen ceden de verdad, también en los demás DLC.
- Los tablones, cajas, carritos y bidones que cortan el paso se apartan andando contra ellos.
- **Andar más suave.** La vista sube y baja sin saltos en escaleras, bordillos y suelos irregulares, y los enemigos no se quedan temblando al perseguirte.
- Se puede registrar a los muertos que llevan guion, como los pantanosos de Point Lookout.

**English:** Containers can be filtered by type and you choose how many items to move. Trading builds one deal, accepted with Y; when visiting a friend, both need 4.2. The Local Flavor can be finished, and breakable walls and floors really break in the DLCs. Loose objects in the way are pushed aside by walking into them. Walking over stairs and rough ground is smoother, enemies no longer jitter while chasing you, and dead swampfolk can be looted.

## Estado de la versión 4.1

- **Animaciones.** Las personas gesticulan al hablar y al escuchar, comen y beben, fuman, se rascan o miran alrededor. Las criaturas y los robots hacen los gestos propios del juego en reposo y al pelear. Es `Settings > Gameplay > Extra Gestures`, encendido de fábrica; apagado, quedan los gestos de hablar, comer y estar sentado.
- Un golpe solo hace encogerse a quien tiene ya tullida esa parte del cuerpo, como en el original.
- **Cada uno en su sitio.** Los personajes trabajan, comen, se sientan y duermen donde les toca. Los camareros atienden en la barra, nadie se queda de pie encima de una silla, los guardias vuelven a su puesto después de pelear y quien huye se aleja del peligro.
- **Tranquility Lane.** Las tareas de Betty se pueden completar, también en la campaña con amigos.
- **Con amigos.** Todos salen en la brújula. En la campaña, al invitado que cae se le levanta con un estimulante; si no va nadie, se levanta solo a los 20 segundos. Quien entra mientras el anfitrión está en el Vertibird aparece sentado. Conviene que todos tengan la 4.1.
- `Settings > Controls > Grip Draw/Holster` quita lo de guardar y sacar el arma con el grip derecho lejos de las fundas.

**English:** Many more of the original gestures for people, creatures and robots, and characters that work, eat, sit and sleep where they should. Betty's tasks in Tranquility Lane can be completed. With friends: everyone is on the compass, a fallen guest can be raised with a stimpak in a campaign, and those who join while the host is in the Vertibird appear seated.

## Estado de la versión 4.0

- **Campaña entre todos.** Al lanzar una baliza puedes abrir la partida como campaña. Tus amigos entran con el código, o desde la lista de balizas si los tienes guardados; no sale en la lista pública.
- Al entrar, cada uno elige su personaje entre los de tu partida, o se hace uno. Sube de nivel y se guarda en ella, también si se corta la conexión. Su partida no cambia.
- Todos pueden hablar con los personajes, elegir respuestas y avanzar las misiones. Para cruzar a otro sitio se le pregunta al anfitrión. El chat de voz se enciende solo y se puede quitar.
- Las voces del juego son las originales: hablan a un solo protagonista, que es quien elige en ese momento.
- **Hasta 4 jugadores**, en visitas y en campaña. Todos necesitan la 4.0.
- **Saltarse el Refugio 101.** En New puedes leer lo que pasó, hacer tu personaje y empezar en la puerta. Desde ahí también se puede invitar a los amigos, y cada uno aparece al acabar su ficha.
- Los cambios de la 4.0 se han probado en PC con cuatro jugadores simulados; falta comprobarlos entre varias gafas.

**English:** Campaign together: play the story of one save with up to 4 players. Friends join with a code, or from the beacon list if you have saved them. Everyone has a character that lives and levels up in the host's save, and can talk, choose answers and advance quests. You can also skip Vault 101 and start at its door.

## Estado de la versión 3.3

- Cooperativo para tres. Al lanzar una baliza, de ayuda o pública, el juego pregunta para cuántos jugadores es: uno o dos. La baliza para dos sigue puesta, y en la lista pública, hasta que la partida está llena.
- Los tres se ven, con su cara, su ropa y sus manos, y pueden hablar. Lo que uno coge, abre o mata cambia para los tres, y los enemigos van a por el que tengan más cerca.
- Si uno se va, el otro sigue y su sitio vuelve a quedar libre. `BLOCK` echa solo a ese jugador.
- Para abrir una partida de tres y para verse los dos invitados hace falta la 3.3. Con versiones anteriores se sigue jugando: un invitado con la 3.2 puede ocupar el primer sitio, pero no ve al otro invitado.

## Estado de la versión 3.2

- Las cucarachas de la huida del Refugio 101 vuelven a atacar, y los perros de los saqueadores y de Talon Company también. Desde la 2.6.6 no hacían nada al verte.
- Las patrullas de los Proscritos y otros personajes neutrales con un radio de vigilancia avisan a quien se acerca y, si no se aparta, atacan, como en el original.
- Al salir a un exterior, la pantalla de carga espera a que esté cargado el horizonte, hasta 6 segundos más.

## Estado de la versión 3.0.1

- También funciona en Quest 2.
- Las palancas de las puertas de los Refugios 92, 106 y 112, y la del 101 al volver, abren su puerta. Antes desaparecía la consola y la puerta no se movía. Las partidas en las que ya había desaparecido la recuperan al cargar.
- Modo Quality: los robots, el portón de Megaton, las puertas y otras cosas de metal brillan como el acero de las armas, con el óxido mate. En las casas de chapa cada plancha tiene su propio grado, de mate a acero; sus puertas no llevan ese brillo, y la de la muralla de Megaton, por dentro, muy poco.
- La última nevada del Yermo: el 1 de enero, según el reloj de las gafas, nieva en todo el Yermo Capital, también en Megaton y en Washington, con luz de invierno y un aviso de Vault-Tec al salir. Megaton se llena de luces: el árbol junto a la bomba, guirnaldas entre las pasarelas y en el bar de Moriarty, y un «Happy New Year» con su estrella en el portón. Son objetos del propio juego, leídos de tu copia; en el bar hay además un cartel y una corona hechos para F3Quest. No hace falta conexión, no cambia la partida y el 2 de enero ya no está.
- Viaje rápido: ya no lo impide un enemigo que está lejos ni se queda apagado al salir por una puerta de una zona que no lo permite, como la entrada de Project Purity.
- Las facciones que te atacan por un delito lo olvidan a los tres días de juego sin más delitos ni peleas. Antes no lo olvidaban nunca: tras matar a un comerciante, los robots de Tinker Joe disparaban siempre.
- La barra de salud vuelve al visor. En `Settings > Display > Health Bar` se elige: `HUD` o `Left Hand`.
- `Settings > Report a Problem` abre en el navegador de las gafas un informe de GitHub ya relleno, con la versión, el sitio y el final del registro. Lo envías tú, con tu cuenta, después de leerlo.
- Sin mandos, junto a cada mano salen pistas con el dibujo del gesto que hace falta, hasta que se aprende. En `Settings > Hands` está la lista entera de gestos y se quitan o se vuelven a ver las pistas (`Hand Hints`).
- Sin mandos, los avisos del juego nombran el gesto en vez del botón (`Pinch: Talk to...`).

## Estado de la versión 3.0

- Jugar sin mandos: al soltarlos, el juego sigue tus manos dedo a dedo y los botones pasan a ser gestos (ver [Sin mandos](#sin-mandos)). Al coger un mando todo vuelve a ser como antes.
- Se anda inclinando el puño izquierdo cerrado, como una palanca, y se gira ladeando la mano derecha abierta, con la palma hacia abajo.
- El arma se saca y se guarda con el pulgar: con el índice estirado y los otros tres dedos cerrados, arriba la saca y abajo la guarda. Ese índice es el gatillo.
- Los menús se manejan con un láser que sale de la mano derecha: señalar elige y pellizcar acepta. De cerca, se tocan con el índice.
- El Pip-Boy se abre al mirarse la muñeca izquierda, como un reloj.
- La salud va en pequeño encima de la mano izquierda, siempre derecha y de cara a los ojos. También con los mandos.
- En el exterior los personajes también parpadean, miran y mueven los labios al hablar.
- En las misiones del Pip-Boy, el stick derecho sube y baja los objetivos que no caben. La misión activa se guarda con la partida.

## Estado de la versión 2.8

- Los cristales del centro de Proyecto Pureza son transparentes, sin el velo gris. Los tubos y frascos de cristal que van juntos se pintan en su orden, vistos desde cualquier lado.
- Las rejas de tubería, las escaleras altas de las alcantarillas y otras puertas grandes se pueden usar desde donde uno llega andando, también por fuera.
- En la simulación de Operation Anchorage conservas el Pip-Boy, la brújula y la marca del objetivo.
- Los acentos franceses y del resto de idiomas europeos salen bien en subtítulos, notas y avisos.

## Estado de la versión 2.7.1

- En Proyecto Pureza puedes apuntar a las rejas del conducto y pulsar **A** para salir. Se mantienen los requisitos de misión.
- Al salir de un hormiguero apareces en la pendiente exterior, fuera del hueco.

## Estado de la versión 2.7

- Las granadas conservan el impulso al soltar el gatillo y salen con un arco hacia delante aunque la mano ya esté bajando.
- Los personajes buscan el suelo más próximo a sus pies al aparecer y mantienen la animación del asiento. Gob usa sus puestos de barra tras la escena de la radio.
- Los objetos lejanos del atlas de edificios, incluidas las torres eléctricas, usan la transparencia de la textura.
- Si algo falla, usa **Settings > Report a Problem**. Los informes son públicos: revisa el texto antes de enviarlo.
- Para salir de un atasco, activa **Settings > Emergency Flight**, sube con **B** y baja con **A**. Desactiva el vuelo al aterrizar.

## Estado de la versión 2.6.6

- Rivet City: los comerciantes que se iban a dormir y volvían con el jugador delante podían quedarse invisibles. Ahora vuelven a verse. También se suben bien las escaleras del portaaviones.
- Las puertas que el juego pone abiertas desde el principio, como los mamparos del Jefferson Memorial, ya no salen cerradas, y las torretas de techo ya no caen al suelo.
- Trepando por los escombros de la ciudad ya no se sale del mapa: están los muros invisibles del original.
- Los saqueadores ya no cruzan las barricadas; como mucho apartan cosas sueltas, como un carrito.
- La servoarmadura de los Proscritos se ve negra y roja, y sus torretas ya no disparan a quien no es su enemigo.
- La salud del enemigo sale en rojo cuando es hostil, la luz del Pip-Boy sale del casco si se lleva uno de servoarmadura, y se puede curar a un compañero acercándole un estimulante.
- Los cambios de la 2.6.6 se han probado en PC; falta comprobarlos en las gafas.

**English:** Rivet City vendors who went to sleep and came back while you were there could stay invisible; now they show up again, and the carrier's stairs can be climbed properly. Doors the game leaves open from the start, such as the Jefferson Memorial bulkheads, are no longer closed, and ceiling turrets no longer drop to the floor. Climbing over city debris no longer takes you out of the map: the original's invisible walls are in place. Raiders no longer cross barricades; at most they push loose things aside, such as a cart. Outcast power armor is black and red, and Outcast turrets no longer shoot at anyone who isn't their enemy. Enemy health shows in red when hostile, the Pip-Boy light comes from the helmet when wearing a power armor one, and you can heal a companion by holding a stimpak to them. The 2.6.6 changes have been tested on PC, but not yet on the headset.

## Estado de la versión 2.6.5

- Los muertos ya no se quedan de pie hasta que los coges. Pasaba sobre todo al salir de un sitio o guardar mientras un cuerpo caía, y con los robots. Los que ya se guardaron de pie siguen así hasta que los cojas.
- Al visitar la partida de un amigo se pueden abrir puertas, forzar sus cerraduras y usar ordenadores: lo que se desbloquea o se apaga, como puertas y torretas, cambia también en la partida del anfitrión.
- Para lo del visitante, los dos jugadores necesitan la 2.6.5. Un desconocido necesita permiso del anfitrión para las cerraduras y los ordenadores. Las cajas cerradas con llave y los botones de pared aún no se pueden usar de visita.
- Los cambios de la 2.6.5 se han probado en PC; falta comprobarlos en las gafas, también entre dos gafas.

**English:** Dead bodies no longer stay standing until you grab them. It mostly happened when leaving a place or saving while a body was falling, and with robots. Bodies already saved standing stay that way until you grab them. When visiting a friend's game you can open doors, pick their locks and use computers: whatever you unlock or turn off, such as doors and turrets, also changes in the host's game. Both players need 2.6.5 for this, and a stranger needs the host's permission for locks and computers. Locked containers and wall buttons can't be used while visiting yet. The 2.6.5 changes have been tested on PC, but not yet on the headset or between two headsets.

## Estado de la versión 2.6.4

- El agua de cuevas, túneles y edificios ya no sale como un plano blanco: tiene su color, olas y profundidad.
- Los brazos, el cuello y el escote que deja ver la ropa tienen el mismo tono que la cara, también en los necrófagos.
- Al volar en modo desarrollador, las piernas cuelgan sueltas en vez de andar en el aire.
- Los cambios de la 2.6.4 se han probado en PC; falta comprobarlos en las gafas, también cuánto tardan en cargar los sitios con mucha gente o mucha agua.

**English:** Water in caves, tunnels and buildings no longer shows as a flat white plane: it has its own colour, waves and depth. Arms, neck and chest left visible by clothes now match the face, on ghouls too. When flying in developer mode, legs hang loose instead of walking in the air. The 2.6.4 changes have been tested on PC, but not yet on the headset, including loading times in places with many people or a lot of water.

## Estado de la versión 2.6.3

- Menos tirones en el exterior a 72 Hz jugando con batería: las gafas suben la velocidad de la gráfica cuando va justa. En los sitios más cargados, en modo Quality, puede seguir bajando de 36 fotogramas.
- Galaxy News Radio ya no se queda dando solo noticias: vuelven a sonar las canciones.
- Los papeles y las manchas de las calles ya no flotan: quedan pegados al suelo.
- Los cepos y otras trampas ya no llevan encima una caja gris.
- Los necrófagos y supermutantes que mueren lejos de ti caen tendidos, no cabeza abajo.
- Las calcomanías de las paredes y del suelo (carteles, marcas, losas) ya no se ven con un punteado.
- Cada arma suelta su casquillo, o ninguno si no le toca, y los casquillos quedan tumbados en el suelo.
- Los objetivos de las misiones salen en su sitio en el mapa, y la flecha de la brújula lleva por el camino más corto.
- El modo Quality es más ligero al aire libre: no pinta lo que tapan los edificios, y baja un poco la resolución cuando la gráfica no llega. Esto último está por confirmar en las gafas.
- Los cambios de la 2.6.3 se han probado en PC; falta comprobarlos jugando en las gafas.

**English:** Less stutter outdoors at 72 Hz on battery: the headset raises the GPU speed when it is struggling. The heaviest places can still drop below 36 frames in Quality mode. Galaxy News Radio no longer gets stuck on news: the songs play again. Street papers and stains no longer float above the ground. Bear traps and other traps no longer show a grey box on top. Ghouls and super mutants that die far from you now lie on the ground instead of standing on their heads. Decals on walls and floors no longer flicker with dots. Each weapon ejects its own casing, or none if it should not, and casings lie flat on the ground. Quest objectives appear in the right place on the map, and the compass arrow follows the shortest route. Quality mode is lighter outdoors: it does not draw what buildings hide, and it lowers the resolution a little when the GPU cannot keep up (the resolution change is yet to be confirmed on the headset). The 2.6.3 changes have been tested on PC, but not yet on the headset.

## Estado de la versión 2.6.0

- **Solid NPCs in Combat** está optimizado: en las pruebas en PC, las peleas cuestan ahora menos con la opción encendida que apagada. Ahora viene encendida de fábrica, también al actualizar; se apaga en **Settings > Gameplay**. Falta medirla en las gafas.

**English:** Solid NPCs in Combat has been optimized: on PC tests, fights now cost less with it on than with it off. It is now on by default, also after updating; you can turn it off in **Settings > Gameplay**. It has not been measured on the headset yet.

## Estado de la versión 2.5.0

- La subida de nivel y la pausa ya no pueden quedarse abiertas sin verse.
- El Fat Man y las armas pesadas se sujetan con las dos manos, y las nudilleras se ven puestas.
- Los cadáveres colocados del juego aparecen tendidos en su postura, y la servoarmadura pide entrenamiento.
- El Pip-Boy marca con (+) o (-) las armas y la ropa mejores o peores que lo que llevas.
- Con la opción **Settings > Gameplay > Solid NPCs in Combat** (apagada de fábrica, porque gasta más procesador), los personajes que pelean rodean paredes y muebles y casi no se hunden en el suelo. Una puerta a medio abrir no hace caso a otra pulsación.
- En cooperativo, el invitado puede comprar y vender a los comerciantes. Necesita la 2.5 en las dos gafas.
- Trastorillo da pistas de las figuras de origami que faltan, y el panda rojo está también en el aula al volver al Refugio 101.
- Los cambios de la 2.5.0 se han probado en PC; falta comprobarlos jugando en las gafas.
- La elección de habilidades tras el G.O.A.T., S.P.E.C.I.A.L. y la subida de nivel se abren delante de ti, no en la muñeca.
- Tu vida sale encima de la brújula, y el nombre y la vida del enemigo al apuntarle, mirarle o darle.
- En cooperativo, el invitado oye a los personajes que hablan con el anfitrión y también la música de Galaxy News Radio. Los diálogos necesitan la 2.4 en las dos gafas.
- Intense Training y Tag! abren su menú al subir de nivel, y funcionan Bloody Mess, Deep Sleep y el descanso en la cama propia. Los cambios de la 2.4.0 y la 2.4.1 se han probado en PC; falta comprobarlos jugando en las gafas.
- Las personas y criaturas que saben nadar salen a flote. Las demás evitan el agua profunda. Los reflejos de las orillas se atenúan a 24 metros para evitar parpadeos al mover la cabeza.
- Port Dev empieza desactivado y el cielo mantiene la hora elegida.
- El motor incluye interiores y exteriores, ciclo de día y noche, clima, diálogos, inventario, combate, V.A.T.S., guardado e importación de partidas de PC.
- [La revisión de misiones](MISIONES.md) documenta 106 recorridos automáticos en PC que incluyen la campaña y los cinco DLC. Solo se ha probado parte del juego en las gafas.
- El [cooperativo para dos o tres](COOPERATIVO.md) sigue en alfa. Puedes pedir ayuda por baliza desde la pausa y usar chat de voz opcional.

## Conexiones y Live Report

Al iniciar, F3Quest consulta GitHub para buscar actualizaciones. Al abrir la pausa, consulta al servidor de salas como máximo una vez cada cinco minutos para saber si el autor está disponible. Envía un identificador aleatorio de las gafas. El cooperativo por internet también usa [el servidor de salas](servidor/LEEME.md), que cuenta cuántos jugadores y partidas hay cada día: solo guarda los totales.

Si aparece **LIVE REPORT**, puedes invitar al autor a observar un fallo. Al confirmar, compartes el nombre y nivel del personaje, su ubicación y la versión de F3Quest. Si el autor entra, recibe el final del registro técnico y datos de los objetos que señale. Puede ver tu dirección IP. Desde la pausa puedes cancelar la solicitud con **CANCEL LIVE REPORT** o terminar la visita.

## Motor y formatos

- **Sin código propietario.** Todo el código es propio. Las únicas bibliotecas de terceros son el cargador OpenXR de
  Khronos (Apache 2.0, `third_party/openxr_loader_1.1.63`), dos decodificadores de sonido de dominio público
  (`third_party/stb_vorbis` para OGG y `third_party/dr_mp3` para MP3) y FFmpeg (LGPL, solo para los vídeos Bink). No se usa ningún SDK cerrado de Meta.
- **Referencia.** La decompilación [f3_decomp](https://github.com/momusdigital/f3_decomp) sirve solo para consultar
  cómo funciona el juego (formatos, convenciones). No se copia código de ella: está reconstruida a partir del
  ejecutable original.

> **¿Vas a continuar el proyecto?** Empieza por [SIGUIENTE_PASO.md](SIGUIENTE_PASO.md).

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

- **Granadas**. Equipa una granada, mantén pulsado el gatillo derecho y suéltalo al mover la mano hacia delante. Si sueltas tarde, el juego conserva el impulso reciente del gesto.
- **Vuelo de emergencia**. Si te quedas atascado, activa **Settings > Emergency Flight > Fly (B up, A down)**. Mantén **B** para subir y **A** para bajar. Suelta ambos para mantener la altura. Sin mandos, pon las dos manos abiertas con las palmas hacia arriba y levántalas: subes despacio unos 40 cm. Desde ahí se anda y se gira igual que en el suelo. Sube la mano derecha, con la palma hacia abajo, para subir y bájala para bajar, más deprisa cuanto más la muevas; ciérrala para quedarte quieto en el aire. Bajar las dos palmas hacia arriba te lleva al suelo. Aterriza antes de desactivarlo. La opción queda guardada. Los mismos botones funcionan en el vuelo de desarrollador.

Casi como Fallout 3 en consola (Xbox 360 / PS3; no salió en PS4): cada acción va al botón que ocupa el mismo sitio en
los mandos Touch, salvo B e Y, que están cambiados (saltar con la mano derecha es más cómodo). Lo que aún no existe en el port queda reservado.

| Mando Touch | Fallout 3 en consola | En F3Quest |
|---|---|---|
| Stick izquierdo | Moverse: a medias anda, a tope corre | Andar hacia donde miras, o correr si está encendido (stick derecho pulsado), más o menos deprisa según lo que se empuje. Con un mensaje de la partida o un menú delante, arriba y abajo eligen, y en el Pip-Boy a los lados cambia de página |
| Stick izquierdo pulsado | Agacharse (sigilo) | Agacharse y levantarse: la vista baja y se anda más despacio. Agacharse de verdad también agacha el cuerpo |
| Stick derecho | Cámara | Girar (suave o por saltos de 45°, según el ajuste del lanzador). En los mapas del Pip-Boy, los arrastra: sobre un sitio conocido, A viaja; en otro punto, pone el marcador. En las misiones, sube y baja sus objetivos |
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
derecho agarra su pantalla para recolocarla (el stick derecho cambia su tamaño); si se suelta lejos de la muñeca, vuelve a su sitio. En el lanzador, **Posture > Seated**
sube la vista a la altura de pie (se mide al entrar y al recentrar la vista). Al moverse, las piernas andan y corren con las animaciones del juego (de pie o agachado, hacia donde se va).

El grip derecho, si la mano no tiene nada que coger, guarda el arma en el inventario, y otro toque la saca. En la cadera o sobre el hombro,
la deja en esa funda. Lo primero se quita en `Settings > Controls > Grip Draw/Holster`; las fundas siguen igual.

### Sin mandos

La misma lista, en el juego: `Settings > Hands`.

| Acción | Gesto |
|---|---|
| Andar | Cerrar el puño izquierdo en vertical, con el pulgar arriba, e inclinarlo hacia donde se quiera ir: más inclinado, más deprisa, hasta correr. Se para al enderezarlo o abrirlo. Si se cierra torcido no anda hasta ponerlo recto |
| Girar | La mano derecha abierta y plana, con la palma hacia abajo: horizontal: ladearla a la izquierda o a la derecha. Vuelta a la horizontal, se para |
| Agacharse | Con la misma mano, bajarla: se agacha tanto como se baje. Al cerrarla se queda a esa altura |
| Levantarse | Con la misma mano, subirla |
| Saltar | Un tirón hacia arriba del puño izquierdo cerrado, andando o parado |
| Postura neutra | **Settings > Hands > Neutral Pose**: con el puño izquierdo cerrado y la derecha abierta, palma hacia abajo, como te resulte cómodo descansar, quédate quieto dos segundos. Ahí el personaje está parado, y desde ahí se inclinan las manos |
| Andar, de otra forma | Pellizcar con la izquierda y arrastrar, como un stick |
| Usar, hablar, abrir | Un pellizco corto con la derecha, o un toque del pulgar con el puño cerrado |
| Sacar el arma | Mano de pistola: tres dedos cerrados, el índice estirado y el pulgar hacia arriba |
| Disparar | Doblar ese índice |
| Guardar el arma | Con el índice estirado, bajar el pulgar. Tarda un segundo en poder salir otra vez |
| Sujetar el arma con las dos manos | Con un arma larga, cerrar la mano izquierda sobre el cañón o el guardamanos. Mientras la sujeta, ese puño no anda ni abre V.A.T.S. |
| V.A.T.S. | Con la mano izquierda cerrada y el índice estirado, doblarlo |
| Recargar | Un toque del pulgar izquierdo con el puño cerrado |
| Coger cosas, armas del cuerpo | Cerrar la mano |
| Puñetazos | Sin arma, el puño cerrado |
| Pip-Boy | Mirarse la muñeca izquierda como un reloj; bajar el brazo lo cierra (si sale delante, mirársela otra vez). También se abre tocándola con el índice derecho; mantenido, la luz |
| Pausa | Pellizcar con la palma izquierda hacia la cara |
| Menús | El láser de la mano derecha: señalar elige, pellizcar acepta, y pellizcar y arrastrar mueve las listas y el mapa. De cerca, tocar con el índice. Volver: pellizco corto con la izquierda |

## Partidas del PC

Las partidas del Fallout 3 de PC (`.fos`, en `Documentos/My Games/Fallout3/Saves`) se pueden seguir en las gafas: cópialas a
`Download`, elige `Import` en el menú de inicio (o `Import PC saves` en la pantalla de la app) y marca una o varias. Salen en
`Continue` y `Load`, y el fichero original no se toca. Pasan el personaje, lo que lleva, las misiones, el mapa, los
contenedores, los muertos y los compañeros. No pasan los efectos de drogas a medias, lo que estuviera haciendo cada personaje ni
lo que añadan mods que no estén en las gafas.

`Export`, en el mismo menú, deja una copia de todas las partidas de las gafas (`.f3q`) en `Download/F3Quest`, para guardarlas en el
PC o llevarlas a otras gafas; `Import` las trae de vuelta. El Fallout 3 de PC no abre los `.f3q`.

Las que vinieron de un PC salen además en `.fos`, para seguirlas allí (**en pruebas**: conserva la partida original). Se parte
del `.fos` importado y se cambia en él solo lo que ha cambiado aquí (`src/world/export_pc.cpp`, `src/data/fos_write.cpp`), así que
hace falta haberlo importado con esta versión o una posterior; una partida empezada en las gafas no tiene de dónde partir.
`f3info exporta <Data> <partida.fos>` comprueba la ida y la vuelta.

Cada sesión deja su registro técnico en `Android/data/io.f3quest/files/registro_*.txt` (las 5 últimas, 2 MB como mucho cada
una): versión, celdas, fases de misión, partidas, errores, fotogramas por segundo y tiempos. De los diálogos
apunta quién habla y el número de la frase, no el texto. El registro no contiene el nombre del personaje. Si aceptas una visita de Live Report, el autor recibe el tramo final.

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

A los proyectos que han hecho posible F3Quest (f3_decomp, FRIK, VRIK, Fallout: New Virtual Reality, OpenXR, stb_vorbis y dr_mp3): ver [AGRADECIMIENTOS.md](AGRADECIMIENTOS.md).

Fallout 3 es una marca de ZeniMax Media Inc. Este proyecto no está afiliado ni respaldado por Bethesda ni por
ZeniMax.
