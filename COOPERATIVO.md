# Cooperativo de F3Quest

## Modalidades acordadas para la 0.9 y siguientes

- **Ayuda por baliza.** El visitante viaja con su **personaje del online** (desde la 1.5; ver el punto 14), que va creciendo de
  partida en partida. El de su partida personal ni se usa ni cambia. En la lista pública
  aparecen el nombre y nivel de quien pide ayuda. Al seleccionar una baliza se ve el lugar.
- **Campaña cooperativa (diseño, pendiente de implementar).** Se entra por la misma vía, pero el visitante controla
  un compañero fijo de esa campaña. El anfitrión guarda el personaje, su inventario, equipo, experiencia y nivel.
  El visitante puede subirlo de nivel. No se importa el personaje de la partida personal del visitante ni se exporta
  el progreso del compañero. Se mantienen las características normales de acompañante.
  Propuesta para desconexiones y partidas en solitario: devolver el mismo actor a la IA y recuperar el control al
  reconectar. Probar que nunca coexistan el control humano y el de la IA, que guardar y cargar conserve la progresión
  y que el invitado no duplique objetos al volver. Falta decidir cómo se asigna el compañero.
- **Amigos (probado localmente).** En una visita por internet, ambos eligen `ADD FRIEND` en la pausa.
  La lista `SAVED FRIENDS` permite borrar contactos. Una baliza pública de un amigo mutuo muestra
  `FRIEND` junto a su nivel aunque cambie el código. Solo el anfitrión que guarda al visitante comparte
  con él su identificador de instalación en la lista. No se muestra presencia fuera de la baliza.
  Bloquear borra la amistad local. La amistad no concede permisos de inventario.
  Requiere el nuevo cliente y actualizar el servidor de salas. Probar con dos Quest antes de publicar.

Las decisiones anteriores prevalecen sobre las propuestas del estudio histórico que sigue.

## Estudio inicial

Estudio del 24 de diciembre de 2026 sobre la 0.7 (`31f1bcf`). **La fase 1 está programada** (apartado 12), con
anfitrión e invitado, y va en la 0.9. Falta probarla con dos gafas. **La baliza de ayuda también** (apartado 13), solo la
señal: falta probarla en las gafas. El resto es la propuesta y las decisiones que hacen falta.

**Sobre «proton».** La petición dice «con proton». Se entiende que es **Photon** (Exit Games), el servicio de red para
juegos. Proton, a secas, es la capa de Valve para usar juegos de Windows en Linux, y no
sirve para esto.

Cómo leer este documento: **[C]** es comprobado (en el código, en una medida o en la página enlazada); **[S]** es
supuesto o estimado, y hay que confirmarlo.

## 1. Resumen y recomendación

1. **Se puede hacer, y la idea encaja con el motor.** El anfitrión lleva el mundo entero, como ahora. El invitado entra en
   él como un personaje más con la marca de compañero (`SetPlayerTeammate`), movido por sus gafas en vez de por la IA.
2. **Photon no.** Funciona técnicamente, pero es código cerrado y choca con la norma del proyecto. Además, su plan gratuito
   de Realtime no permite publicar, y su biblioteca de Android añade unos 45 MB a un APK que hoy ocupa 5,3.
3. **En su lugar:** en la misma wifi, conexión directa con código propio y sin ninguna biblioteca. Entre dos casas,
   **libdatachannel** (código abierto, MPL 2.0) con un servidor pequeño para el código de sala y un retransmisor para
   cuando los routers no dejen conectar directamente. Coste previsto: 0 € al mes.
4. **Empezar por lo mínimo:** dos gafas en la misma wifi, en la misma celda, viéndose cuerpo, cabeza y manos. Sin
   partida, sin guiones y sin Internet. Si eso no convence en VR, se para ahí sin haber tocado el juego.
5. **Lo difícil no es la red.** El motor, como el Fallout 3 original, da por hecho que hay un solo jugador: el tiempo se para en los
   menús y en V.A.T.S., y solo existe la zona que rodea al jugador. Por eso el invitado va **con** el anfitrión y no por
   su cuenta.

Lo que no entra en esta propuesta: más de dos jugadores, jugadores en celdas distintas, y jugar el nacimiento y la
infancia en compañía.

## 2. Photon

Hay dos productos que valdrían para un motor propio en C++. **[C]**

| | Realtime Core | Fusion Core |
|---|---|---|
| Qué es | Salas y mensajes ([introducción](https://doc.photonengine.com/realtime-core/v6/realtime-core-intro)) | Una capa por encima, con sincronización de objetos ([descarga](https://doc.photonengine.com/fusion-core/v3/getting-started/sdk-download)) |
| Android arm64 | Sí, NDK 25 y C++20 ([plataformas](https://doc.photonengine.com/realtime-core/v6/getting-started/sdk-download)) | Sí, C++20 |
| Cómo se consigue | Descarga; la [página de SDK](https://www.photonengine.com/sdks) pide iniciar sesión | «Contact us»: hay que pedirlo |
| Tamaño añadido | 44,97 MB en Android arm64, según su tabla | No lo dicen |
| Gratis | 20 conectados, **solo para desarrollar** | 100 conectados, se puede publicar, una app por cuenta |
| De pago | 200 conectados, 8 $/mes | 200 conectados, 8 $/mes |

Precios: [guía de planes](https://doc.photonengine.com/photon/current/pricing),
[Realtime](https://www.photonengine.com/realtime/pricing) y [Fusion](https://www.photonengine.com/fusion/pricing).

**Qué obliga a meter en el APK [C]:** bibliotecas ya compiladas, sin su código fuente (la licencia define el SDK como
«object code»), y un App ID de una cuenta de Photon. F3Quest compila hoy en C++17, así que habría que pasar a C++20 al
menos lo que use Photon.

**Por qué choca con las normas.** El README dice «Sin código propietario» y `TAREAS.md`, «nada de código cerrado»; las
excepciones hasta ahora son bibliotecas abiertas. Photon no lo es, y nadie podría recompilar F3Quest entero sin aceptar su licencia.

**Otros problemas de su [licencia](https://www.photonengine.com/terms/licenseterms) [C]:**

- El software gratuito de prueba es solo para uso interno, y no puede ir en una aplicación que se entregue a otros.
  La guía de planes dice lo mismo del plan de 20: publicar con él no está cubierto. Pasar el APK a amigos ya es dudoso.
- Prohíbe usar ese software de prueba con un «Mod», que define de forma muy amplia. No está claro si F3Quest contaría **[S]**.
- Transmitir voz propia por su red pide permiso escrito. Para voz tienen otro producto, Photon Voice.
- Si alguien reclama por propiedad intelectual, el cliente responde ante ellos.
- Pueden dar por terminado el servicio con 12 meses de aviso, y sin sus servidores el cooperativo deja de funcionar.

**A su favor:** resuelve de golpe salas, códigos, servidores y retransmisión, y hay quien lo mantiene. También tiene
[mensajes directos entre jugadores](https://doc.photonengine.com/realtime-core/v6/manual/direct-messaging), aunque ellos
mismos los desaconsejan salvo casos muy concretos.

**Para usarlo haría falta** crear la cuenta, aceptar la licencia y cambiar la norma del proyecto. No se ha creado
ninguna cuenta ni descargado ningún SDK.

## 3. Alternativas de código abierto

| | Licencia | Entre dos casas | Cifrado | Dependencias | Para F3Quest |
|---|---|---|---|---|---|
| Sockets propios | Nuestra | No | No | Ninguna | **Fase 1**, misma wifi |
| [ENet](http://enet.bespin.org/Features.html) | [MIT](https://github.com/lsalzman/enet/blob/master/LICENSE) | No trae cómo atravesar el router | No trae | Ninguna | Buena en wifi; se queda corta fuera |
| [libjuice](https://github.com/paullouisageneau/libjuice) | MPL 2.0 | Sí, directa o retransmitida | No | Ninguna | Alternativa pequeña: habría que poner cifrado y reenvíos |
| [libdatachannel](https://github.com/paullouisageneau/libdatachannel) | MPL 2.0 | Sí (usa libjuice) | Sí | Mbed TLS, usrsctp, plog, libjuice | **Recomendada** |
| [GameNetworkingSockets](https://github.com/ValveSoftware/GameNetworkingSockets) | BSD 3 | [Sí, con servidor propio](https://github.com/ValveSoftware/GameNetworkingSockets/blob/master/README_P2P.md) | Sí | [OpenSSL o libsodium, y protobuf](https://github.com/ValveSoftware/GameNetworkingSockets/blob/master/BUILDING.md) | Muy buena, más pesada de compilar; su guía no trata Android |

Datos leídos en las páginas enlazadas **[C]**; la última columna es valoración propia.

**Por qué libdatachannel:** su README nombra Android entre las plataformas, trae canales fiables y no fiables en la misma
conexión, cifra siempre y evita escribir protocolo propio. Todas sus piezas son abiertas:
MPL 2.0 (libdatachannel y libjuice), Apache 2.0 o GPL
([Mbed TLS](https://github.com/Mbed-TLS/mbedtls), se elegiría Apache), BSD
([usrsctp](https://github.com/sctplab/usrsctp/blob/master/LICENSE.md)) y MIT
([plog](https://github.com/SergiusTheBest/plog/blob/master/LICENSE)). La MPL solo obliga a publicar los cambios que se
hagan en sus propios ficheros. Aun así, **son cinco bibliotecas nuevas y hay que aprobarlas**. Falta compilarla con el NDK
29 y medir lo que ocupa **[S]**.

### Servidores, coste y código de sala

Entre dos casas hacen falta tres cosas:

| Pieza | Para qué | Opción propuesta | Coste |
|---|---|---|---|
| Encuentro | Junta a los dos por el código de sala; después no pasa nada por él | Programa nuestro en Cloudflare Workers y Durable Objects | [Plan gratuito](https://developers.cloudflare.com/durable-objects/platform/pricing/): 100.000 peticiones al día |
| STUN | Dice a cada uno su dirección pública | El mismo servicio TURN | Incluido |
| TURN | Retransmite si no hay conexión directa | [Cloudflare TURN](https://developers.cloudflare.com/realtime/turn/faq/) | 1.000 GB al mes gratis; después, 0,05 $/GB |

La alternativa sin Cloudflare es un servidor alquilado con el retransmisor libre
[coturn](https://github.com/coturn/coturn): en [Hetzner](https://www.hetzner.com/cloud/), desde 5,49 € al mes sin IVA. Es
más trabajo, porque hay que mantenerlo al día.

- **Quién paga:** el dueño de la cuenta. Con las cuentas del apartado 7, los 1.000 GB dan para unas
  12.000 horas de pareja al mes aunque **todo** se retransmita. Si la cuenta gratuita pide tarjeta, no está comprobado **[S]**.
- **Cuántas parejas necesitarán TURN:** no hay cifra reciente para casas. Una medida antigua de
  [webrtcHacks](https://webrtchacks.com/usage-stats/) daba un 12 % de llamadas que no llegaban a conectar, casi siempre por
  el router o el cortafuegos. Para hacer cuentas, supongamos una de cada cinco **[S]**.
- **Claves:** la del TURN se queda en el servidor, que da a cada pareja
  [credenciales que caducan](https://developers.cloudflare.com/realtime/turn/generate-credentials/). En el APK no va
  ningún secreto **[C]**.
- **Privacidad:** en conexión directa cada uno ve la dirección IP del otro. Entre amigos parece asumible; se podría
  ofrecer «solo por retransmisor».

**La invitación:** el anfitrión recibe un código de 6 letras, se lo dice al amigo por donde sea y el amigo lo escribe. Son
solo letras porque el teclado que ya hay en el juego no tiene números. Sin la I y la O quedan 24, o sea, unos 190 millones
de códigos. Caduca a los 10 minutos, vale una vez y el servidor limita los intentos. No hay cuentas ni lista de amigos.

Las invitaciones propias de Meta exigen su Platform SDK y registrar la app con ellos. Es otro SDK cerrado: descartado.

**Dónde se pone: decidido, dentro del juego**. Fallout 3 no tiene nada parecido, así que
se añaden solo dos opciones a menús que ya existen, con su mismo aspecto y en inglés (aprobado el mismo día):

- **Quien invita: menú de pausa.** Una línea más, `INVITE A FRIEND`, junto a `SAVE GAME` y `SETTINGS`. Al elegirla, sale el
  código en un mensaje de los de siempre. Con un amigo dentro, en su lugar sale la de salir (más abajo).
- **Quien entra: menú de inicio.** Una opción más, `Join`, debajo de `Load`. Pide el código con el teclado que ya se usa
  para el nombre del personaje. Las dos quedan para jugar entre dos casas: en la misma wifi basta la baliza (más abajo).
- **Avisos** con el estilo de los del juego: «Your friend has joined», «Connection lost».

El teclado del nombre está hoy dentro de `android/game_vr.cpp` y sale con la partida en marcha: hay que sacarlo de ahí para
usarlo desde el menú de inicio. El menú de pausa para el mundo, así que el código tiene que seguir valiendo al cerrarlo.

### La baliza de emergencia

Cada uno juega **su** partida. Uno pide ayuda; el otro la busca, le sale en el mapa y en la radio, y al llegar allí pasa a la
partida de su amigo. Encaja con el juego: Fallout 3 ya tiene señales de socorro por radio («Vault 101 Emergency
Frequency», «Ranger Emergency Frequency») **[C]**.

**Decidido el 24 de diciembre de 2026** (puntos 1 a 4: apartado 13; 5 y 6: apartado 14). Sustituye a la propuesta
anterior, en la que la señal aparecía sola:

1. **Lanzar la baliza, desde la pausa.** Abre la sala como anfitrión, sin más pasos. Con ella puesta, la misma línea la quita.
2. **Detectar, también desde la pausa.** Es algo que hace el jugador, no automático: busca balizas de amigos.
3. **Si encuentra una:** marca en el mapa del Pip-Boy donde está el amigo, y una emisora más en la radio, con un SOS y su
   nombre de jugador.
4. **En la misma wifi no hay que emparejar nada.** `INVITE A FRIEND` y `Join` quedan para entre dos casas.
5. **Llegar: viajando desde el mapa**. Se elige al amigo en el mapa del Pip-Boy, como en un viaje rápido,
   y una pantalla de carga lleva hasta él. Sustituye a la propuesta de ir andando hasta la baliza y activarla. Ya está
   programado: apartado 14.
6. **Volver.** En el menú de pausa, mientras se juega juntos, sale la línea **«Back to My Own Business»** (en
   mayúsculas, como las demás de ese menú). Quien acudió vuelve a su partida, al mismo sitio, con una carga como la de ida.
   Hecho: apartado 14.
   Si la elige quien pidió ayuda, el otro vuelve a la suya y él sigue donde está. En los dos casos se quita la baliza.

**La flecha de la brújula** se puso más tarde, con el amigo ya en la partida (apartado 21). La idea del principio era que la señal apuntase hacia el amigo; lo decidido
después habla del mapa y la radio.

**¿Hace falta pantalla de carga?** Sí, al menos en la primera versión, y solo para quien acude; quien pidió ayuda sigue
jugando. El terreno y los edificios son los mismos, pero la partida no: en una un personaje está muerto, una puerta abierta
o Megatón destruida, y son otras la hora y las misiones. Hay que guardar la partida propia, recibir lo que cambia en la del
amigo (unos 25 KB) y ponerlo todo.

- **En la calle:** la pantalla de carga del juego, como al cargar una partida. Si los dos están en el mismo mundo exterior, el
  terreno ya está cargado y más adelante podría bastar un fundido a negro. No se ha medido cuánto tardaría **[S]**.
- **En un interior:** la rueda sobre negro, como al cruzar una puerta.

**Límites:** no hay señal si uno está en un mapa que no comparte con el otro (The Pitt, Point Lookout...) ni durante la
infancia. La foto del mundo no se puede sacar con un menú o un diálogo abiertos (`canSave`): se espera a que se cierre.
Entre dos casas, las gafas preguntan al servidor de vez en cuando si hay baliza; hay que contar esas consultas en el plan
gratuito **[S]**.

## 4. Diseño: el anfitrión manda

```
 Gafas del anfitrión                          Gafas del invitado
 GameWorld completo                           GameWorld «espejo»
 (guiones, misiones, IA, combate)             (sin guiones ni IA; solo aplica lo que llega)
        │  estado y sucesos  ───────────────▶        │
        │  ◀─── postura y peticiones                  │
 pinta su vista                               pinta su vista con SU copia del juego
```

- **El invitado pide, el anfitrión decide.** «Activo esta puerta», «disparo desde aquí hacia allí», «cojo esto». Los dados
  (aciertos, botín, IA) solo se tiran en el anfitrión.
- **Cada uno manda en su cuerpo:** cabeza, manos y movimiento se aplican al momento en sus gafas. Esperar a la red para
  mover la vista marearía.
- **Solo viajan números:** formID, posiciones y estados. De una frase se manda qué INFO es y quién la dice; el texto y la
  voz los pone cada copia. Ningún fichero ni texto del juego sale de las gafas.

### Lo que ya juega a favor [C]

- `GameView` ([game_world.h:50](src/world/game_world.h:50)) ya separa el mundo de lo que se ve: mover una referencia,
  activarla, abrir una puerta, hablar, sentarse, morir. Esos avisos son casi la lista de sucesos que hay que enviar.
- La partida guardada ya convierte el mundo en bytes con `persist()`, y **solo con lo que ha cambiado** respecto al ESM. Es
  la «foto» para el invitado al entrar. Diez partidas de prueba ocupan entre 95 y 107 KB. Más avanzadas serán mayores.
- `posePlayerBody` ([player_body.h:199](src/world/player_body.h:199)) saca el cuerpo entero de la cabeza, las manos y los
  dedos. Basta con enviar eso; cada uno calcula los brazos del otro.
- Los personajes ya pisan disparadores, ya son blanco de los enemigos y las muertes que causa un compañero ya dan
  experiencia al jugador ([world_player.cpp:314](src/world/world_player.cpp:314)).
- `f3info` puede hacer de segundo jugador falso desde el PC, así que gran parte se prueba con unas solas gafas.

### El problema de fondo [C]

`0x14` (`kPlayerRef`) significa «el jugador», y aparece en 33 ficheros de `src/` y `android/`; solo en `game_world.cpp`, en 73 líneas.
Convertir todo eso a varios jugadores sería rehacer el motor. La propuesta lo evita:

- En **cada** máquina, `0x14` es quien lleva esas gafas.
- El otro es una referencia especial, con un formID reservado por debajo de `0xFF000800` (ahí empiezan las de `PlaceAtMe`).
- Al enviar y recibir se cambia uno por otro.

Los guiones solo corren en el anfitrión. Para ellos, «el jugador» es siempre el anfitrión, como en el original.

## 5. Sistema por sistema

### Compañeros

- **Hoy:** contratar, esperar y despedir lo hacen los guiones (misión Followers). El motor pone seguir al jugador y cruzar
  puertas con él (`followers`, `bringFollowers`, [world_sim.cpp:344](src/world/world_sim.cpp:344)), y solo con quien
  tiene un paquete de IA de seguir.
- **Se rompe:** el invitado no tiene paquete, así que no cruzaría; y la IA intentaría moverlo.
- **Solución:** marca de compañero del motor (`teammates`) sin paquetes ni IA, y traerlo de forma explícita en cada cambio
  de sitio. **No** se toca la misión Followers. Así no se alteran los guiones, y que el invitado sustituya a Charon o
  vaya además de él queda como regla nuestra (decisión 5).

### Partida guardada

- **Se rompe:** `PlaceAtMe` y los inventarios se guardan enteros, de modo que el invitado se quedaría dentro de la partida
  del anfitrión.
- **Solución:** una marca de «de paso» que `saveGame` se salta. El invitado no guarda el mundo ajeno.
- La foto de entrada solo se puede sacar cuando `canSave()` lo permite
  ([savegame.cpp:577](src/world/savegame.cpp:577)): no se entra en mitad de una conversación o de un menú; se espera.
- `loadGame` avisa si el número de registros no coincide, pero **sigue**. En cooperativo tiene que impedir la entrada.

### Guiones y misiones

- **Qué se sincroniza:** etapas, objetivos, notas y avisos, solo para enseñarlos. El invitado no ejecuta guiones.
- **Se rompe:** cientos de guiones preguntan por la posición, el inventario o la habilidad de `PlayerRef`. Si el invitado
  coge el objeto de una misión, la misión no se entera.
- **Solución:** hablar con personajes de misión y coger objetos de misión es cosa del anfitrión. Si el invitado coge uno,
  va al inventario del anfitrión. En un disparador, el invitado cuenta como un personaje, no como el jugador.
- Es el modelo de *Skyrim Together Reborn*: solo el jefe del grupo avanza las misiones y los demás acompañan
  ([guía](https://pingperfect.com/index.php/knowledgebase/1102/Skyrim-Together-Reborn--Guidance.html)). Es un buen aviso de por
  dónde vienen los fallos.
- **Creación de personaje:** con `inCharGen()` activo no se admite a nadie. Se puede entrar desde la salida del Refugio 101.

### Diálogo

- **Se rompe:** hay una sola conversación y un solo menú abierto (`conversation_`, `menu_`).
- **Solución:** habla el anfitrión. El invitado oye la voz en su sitio y lee los subtítulos, sin poder elegir. Comerciar,
  sí, por su cuenta (2.5).

### Combate

- **Hoy:** el jugador tiene un camino propio (`playerInput`, una sola `playerWeapon_`) y los personajes otro (`shoot`,
  [combat.cpp:1984](src/world/combat.cpp:1984)), que apunta con dispersión de IA.
- **Se rompe:** el disparo del invitado no cabe en ninguno: apunta él, pero no es el jugador. Las ventajas solo existen
  para `0x14` (`hasPerk`), así que se perderían las suyas.
- **Solución:** una entrada nueva, «dispara este actor con este rayo». El invitado calcula en sus gafas el daño de su arma
  con sus habilidades y ventajas; el anfitrión decide si acierta y a quién. Al revés igual: el anfitrión dice «te ha dado
  esto» y las gafas del invitado aplican su armadura y su salud. Es confiar en el amigo: vale para dos conocidos, no para
  partidas públicas.
- El fogonazo sale al momento en las gafas del que dispara; el impacto, cuando lo confirma el anfitrión.
- **Sigilo:** el medidor es del jugador. Entre personajes solo se mira si hay línea de visión
  ([detection.cpp:254](src/world/detection.cpp:254)), así que agacharse no serviría al invitado al principio.
- **Muerte:** hoy, a los 4 s se carga la última partida. En cooperativo se cae en vez de morir
  mientras el otro siga en pie, y solo si caen los dos se carga (decisión 6).
- **Cuerpos y objetos sueltos:** la física la calcula una sola máquina (quien lo agarra, o el anfitrión) y se envía el
  resultado final.

### V.A.T.S.

- **Hoy:** eligiendo, el tiempo va a 0; disparando, a cámara lenta (`timeScale`, [combat.h:397](src/world/combat.h:397)).
  Frena todo el mundo, incluidos los movimientos del jugador.
- **Se rompe:** hay un solo tiempo para dos personas.
- **Propuesta:** cuando el anfitrión lo usa, el mundo se para para los dos, como en el original. El invitado puede seguir
  mirando y moviendo las manos, pero no andar ni disparar, y ve un aviso. El invitado no lo usa hasta una fase posterior.
  Las cámaras de la bala solo las ve quien dispara. Otras opciones: quitarlo en cooperativo, o que no pare el tiempo. Esto
  último cambia el juego original (decisión 4).

### Menús y pausas

- **Hoy:** con un menú abierto, `tick()` termina enseguida y el mundo no avanza
  ([game_world.cpp:666](src/world/game_world.cpp:666)). Hay guiones que cuentan con ello.
- **Propuesta:** los menús del **invitado** no paran nada. Los del **anfitrión** paran el mundo, como ahora, y el invitado
  lo ve quieto con un aviso. Cambiarlo tiene riesgo de romper guiones.
- **Quitarse las gafas:** Android deja de pedir fotogramas. La red va en su propio hilo para seguir diciendo «en pausa» y
  que no parezca un corte. Es posible que el sistema suspenda también ese hilo **[S]**.
- **Esperar, dormir y viaje rápido:** solo el anfitrión. *Skyrim Together Reborn* desactiva esperar y dormir. Aquí basta
  con mandar la hora nueva y llevarse al invitado.
- **Contenedores:** mientras uno tiene abierta una caja, el otro no puede abrirla. Cerraduras y terminales, igual.

### Cambio de celda

- **Hoy:** `here()` ([game_world.cpp:405](src/world/game_world.cpp:405)) dice qué está en marcha: la celda interior del
  jugador o, fuera, 5×5 celdas a su alrededor. Lo demás está parado.
- **Se rompe:** si el invitado se va por su cuenta, en su sitio no hay mundo.
- **Solución:** una correa. En interiores, la misma celda; en el exterior, no más de unos 100 m (la zona garantiza 117 m
  hacia cada lado). Si se aleja, un aviso y luego vuelve junto al anfitrión.
- Las puertas con carga las cruza el anfitrión, y el invitado va con él. Cada uno carga a su ritmo; el que tarda más
  aparece al terminar y mientras tanto no recibe daño.

### Referencias creadas en partida

- **Se rompe:** cada máquina numeraría las suyas desde `0xFF000800`, y el mismo número sería dos cosas distintas.
- **Solución:** solo numera el anfitrión. El invitado recibe «aparece esta base, con este número, aquí». Las listas por
  nivel ya vienen resueltas en la foto (sección `SPWN`).

### Reloj, clima, radio y música

La hora la manda el anfitrión cada pocos segundos, y el clima al cambiar. La música y la radio del Pip-Boy pueden ser de
cada uno.

## 6. Personaje, VR, voz y copias del juego

### Qué lleva y qué se lleva el invitado (propuesta)

Desde la 1.5.1 se elige al viajar: con el personaje propio es como en esta tabla; con el del online, a la partida propia no vuelve nada (punto 14).

| | Entra con | Vuelve a su partida |
|---|---|---|
| Aspecto, S.P.E.C.I.A.L., habilidades, ventajas | Los suyos | Sí |
| Experiencia y nivel | Los suyos | Sí: gana lo mismo que el anfitrión por las muertes |
| Objetos, munición, chapas y desgaste | Los suyos | Sí, con lo ganado y lo gastado |
| Objetos y notas de misión | Se quedan en su partida | No |
| Misiones, mapa, karma y delitos | No cuentan | No: su mundo queda como estaba |

- Se copia el personaje de su última partida guardada. Al irse se escribe **una partida nueva** con su mundo intacto y
  solo su ficha cambiada: si algo falla, la de antes sigue ahí.
- **Detalle técnico:** la sección `CHAR` guarda juntos al jugador y a todos los personajes y cajas. Hay que sacar solo la
  ficha de `0x14` y las ventajas, los efectos y los contadores, no copiar la sección entera.
- Un amigo de nivel 20 en una partida de nivel 3 lo desequilibra todo, y el botín se puede duplicar repitiendo visitas.
  Es la otra cara de dejar llevarse cosas (decisión 3).

### Si se corta la conexión

- A los 2 s sin noticias, el invitado queda quieto y sin recibir daño. Se reintenta durante 60 s; si vuelve, recibe otra
  foto y sigue.
- Si no vuelve: el anfitrión sigue solo y el invitado desaparece de su mundo. En las gafas del invitado se guarda su
  personaje y se vuelve al menú.
- Además, las gafas del invitado guardan su ficha cada minuto, por si se cierra la app o se acaba la batería.
- Si se cae el anfitrión, la visita termina. No se pasa el mando al invitado, porque no tiene la partida completa.

### Postura en VR

- Se envían los pies, el giro, la cabeza, las dos manos, los dedos y si va agachado, 30 veces por segundo. Quien recibe
  pinta con unos 100 ms de retraso para suavizar los huecos.
- Falta pintar **otro** `PlayerBody` (hoy hay uno, `app.body`) y con cabeza, que en el propio se oculta.
- Para saludar y señalar va bien. Chocar las manos tendrá el desfase de la red.

### Voz

- **Al principio, sin voz propia:** una llamada de grupo del sistema de Meta o el móvil. No está comprobado que la llamada
  de Meta funcione con una app instalada a mano como esta **[S]**.
- **Después:** micrófono con AAudio, compresión con [Opus](https://opus-codec.org/license/) (BSD, otra biblioteca que
  aprobar) y el sonido saliendo de la boca del otro. El mezclador tiene sonido 3D, pero solo de sonidos enteros:
  hay que añadirle voz por trozos. Haría falta el permiso de micrófono, que la app hoy no pide.

### Las dos copias del juego

Al conectar, antes de enviar nada más, se compara y, si algo falla, no se entra y se dice qué:

1. Versión de F3Quest, versión del protocolo y `kSaveVersion`.
2. Lista de DLC, **exacta y en el mismo orden**. Si a uno le falta The Pitt, los formID de los DLC siguientes cambian de número.
3. Huella de cada `.esm`, calculada una vez y guardada. Se envía la huella, nunca el fichero.

Los BSA de modelos y sonidos no hace falta que coincidan. Con dos idiomas distintos las huellas no casarán aunque los
formID sí. Para empezar se exige la misma copia; se puede afinar después.

El manifiesto dice hoy que la app solo usa Internet para actualizarse. Habrá que cambiar ese texto y el del README.

## 7. Datos por segundo y rendimiento

### Las cuentas

Cada paquete lleva 56 bytes de envoltorio: 28 de IP y UDP, 12 de cabecera nuestra y 16 de cifrado. Con libdatachannel
serán algunos más. Todo este apartado es una estimación **[S]**, salvo lo que se marca como medido.

| Qué | Cuenta | kbit/s |
|---|---|---|
| Postura de un jugador | (60 + 56) × 30 | 27,8 |
| 12 personajes moviéndose | (12 × 16 + 56) × 15 | 29,8 |
| 54 personajes, lo peor | (54 × 16 + 56) × 15 | 110,4 |
| Sucesos del anfitrión | (40 + 56) × 5 | 3,8 |
| Peticiones del invitado | (40 + 56) × 2 | 1,5 |
| Voz | 24 kbit/s + 56 bytes × 50 | 46,4 |

- **Los 60 bytes de la postura:** pies 9, giro 2, velocidad 2, cabeza 12, manos 24, dedos 3, estado 2, reloj 4; suman 58.
- **Los 16 bytes de un personaje:** número 2, sitio 6, giro 1, velocidad 2, animación 3, estado 1, salud 1.
- **54 personajes** son los que el ESM pone en `Vault101d` (medido con `f3info`; en la partida, muchos están desactivados).

| | Lo normal | Lo peor |
|---|---|---|
| Sube el anfitrión | 108 kbit/s | 188 kbit/s |
| Sube el invitado | 76 kbit/s | 76 kbit/s |
| Total en una hora | 83 MB | 119 MB |

La foto de entrada pesa unos 107 KB: menos de un segundo a 1 Mbit/s. Cualquier conexión de casa sobra. Lo que importa es
el retraso, no la cantidad: por debajo de unos 100 ms debería ir bien **[S]**.

### Riesgos en Quest 3

| Riesgo | Qué se sabe | Qué hacer |
|---|---|---|
| Pintar otro cuerpo | Un personaje tiene entre 13 y 26 piezas y de 7.600 a 13.700 triángulos (medido en `Vault101d`) | Es como un NPC más; medir en la fase 1 |
| CPU del anfitrión | 2,5-9 ms por fotograma en la escena del parto (9 dic.); la 0.8 trabaja en la fluidez de interiores | Red en otro hilo, y no empezar hasta que la 0.8 esté asentada |
| Tirones al montar el cuerpo del otro | El propio se rehace de una vez al cambiar de ropa | Montarlo en otro hilo |
| CPU del invitado | Menor que ahora: no lleva guiones ni IA | — |
| Batería y wifi | Sin medir | Prueba larga en la fase 2 |

## 8. Plan por fases

Cada fase se prueba y se para. `src/net/` sería una carpeta nueva.

| Fase | Qué se consigue | Ficheros | Se da por buena si |
|---|---|---|---|
| **1. Verse** | Misma wifi, misma celda interior, sin partida. Cuerpo, cabeza, manos y movimiento del otro. Sin bibliotecas nuevas | Nuevos: `src/net/link.*`, `src/net/protocol.*`, `android/remote_player.*`, `tools/f3red.cpp`. Enganches: `android/main.cpp` (cuerpo), `src/world/player_body.*` (con cabeza), `SetupActivity.java`, `CMakeLists.txt`, `android/CMakeLists.txt` | Dos gafas 10 min en `Vault101d` sin cortes, a 72 fps y con movimiento suave |
| **2. Entre dos casas** | Lo mismo por Internet, con código de sala, reconexión y comprobación de copias | `third_party/libdatachannel*`, `src/net/link_rtc.*`, `servidor/` (encuentro), `AndroidManifest.xml`, `src/data/esm.*` (huella) | Dos casas, una vez en directo y otra obligando a retransmitir |
| **3. En la partida del amigo** | Entrar en el mundo del anfitrión: personajes, puertas, objetos, voces, subtítulos, cambio de celda. El invitado mira y anda. Se entra con la baliza. **Hecho: viajar, verse, ir detrás y volver, con el mundo quieto (apartado 14)** | `src/net/replica.*`, `src/world/game_world.*`, `savegame.*`, `world_sim.cpp`, `companions.cpp`, `android/game_vr.*`, `extra_refs.*`, `main.cpp`; baliza y opciones: `world_player.cpp`, `compass.cpp`, `player_menus.cpp`, `android/title_menu_vr.*` | Una hora por Megatón y el Yermo; la partida del anfitrión no lleva rastro del invitado |
| **4. Pelear juntos** | Armas, daño, muerte, botín y experiencia. Vuelta a casa con lo ganado | `src/world/combat*.cpp`, `detection.cpp`, `character*.cpp`, `world_player.cpp`, `savegame.cpp`, `android/combat_vr.*` | Limpiar un interior entre dos; cortar la red a mitad y no perder nada |
| **5. Lo demás** | Voz propia, V.A.T.S. del invitado, sigilo, comerciar | `src/audio/mixer.*`, `android/audio_android.*`, `combat_vats.cpp`, `pipboy.*` | Según se decida |

**Fase 1, en detalle.** El lanzador ya tiene, dentro de Tests, «Explore the cell, no game», que entra en una celda sin
partida. Uno abre la sala y el otro lo encuentra por la wifi; si el router no deja, se escribe la dirección. Antes de usar
dos gafas, `f3info` hace de amigo falso desde el PC: anda en círculo y mueve las manos. **Hacen falta dos Quest, cada una
con su copia de `Data`.** Por el código, ese modo ya monta y pinta el cuerpo del jugador (con el mono del Refugio), pero
no se ha comprobado en las gafas **[S]**.

**Las fases 1 y 2 son pruebas técnicas:** no hay partida a la que invitar, así que se arrancan desde Tests, como ese modo.
`INVITE A FRIEND` y `Join` llegan en la fase 3, cuando ya se entra en la partida del amigo.

**Choque con la 0.8.** Las fases 1 y 3 tocan `android/main.cpp`, donde también trabaja la coordinadora. Conviene empezar
cuando la 0.8 esté en `main`.

## 9. Riesgos

| Riesgo | Gravedad | Cómo se reduce |
|---|---|---|
| Misiones atascadas porque el invitado hace algo que el guion esperaba del jugador | Alta | Solo el anfitrión avanza misiones; `f3info partida` con un invitado falso |
| Desajustes: puerta abierta para uno y cerrada para otro | Alta | Comparar una huella de la zona cada pocos segundos y reenviar lo que no case |
| Estropear una partida guardada | Alta | Marca «de paso», partida nueva al volver y nunca encima de la anterior |
| El juego base aún se está probando en las gafas: no se sabrá si un fallo es del cooperativo | Media | Fases 3 y 4 solo sobre una versión estable |
| Datos malformados por la red (`SaveReader` se hizo para ficheros propios) | Media | Límites de tamaño, conexión solo con código y pruebas con datos rotos |
| El servicio gratuito cambia de condiciones | Baja | Servidor nuestro y pequeño; se puede llevar a otro sitio |

Sobre la parte legal, esto no es consejo jurídico: el diseño no copia ni envía nada del juego, cada uno usa su copia, y
hay precedentes de aficionados como [NV:MP](https://nv-mp.com/), para New Vegas. Montar un servicio público en línea se
ve más que un APK, y eso conviene tenerlo presente.

## 10. Decisiones

1. **Photon: decidido, no se usa**. El cooperativo se hará con código propio y bibliotecas
   abiertas.
2. **Bibliotecas nuevas:** ¿se aprueban libdatachannel, libjuice, usrsctp, plog y Mbed TLS (fase 2) y, más adelante, Opus?
   Para la fase 1 no hace falta ninguna.
3. **Qué se lleva el invitado: decidido**. Lleva encima lo suyo y se lleva los objetos que
   coja (apartado 14); los de misión se quedan. La experiencia, también. Nada de misiones.
4. **V.A.T.S.: decidido**. Cuando lo usa el anfitrión, el mundo se para para los dos.
5. **¿El invitado ocupa el hueco del compañero o va además de él?** *Propuesta: va además; Dogmeat y los demás siguen.*
6. **Caer: decidido, el visitante vuelve a su partida**, vivo y con la salud que tenía al irse. Sustituye a la
   idea anterior de caer al suelo 30 segundos. El anfitrión muere como siempre (apartado 14).
7. **Invitar: decidido, dentro del juego**. Con `INVITE A FRIEND` en la
   pausa y `Join` en el menú de inicio (apartado 3), en la fase 3. Para pedir ayuda, **baliza y señal de radio** (idea
   suya), con **dos líneas en el menú de pausa: lanzarla, que abre la sala, y detectar las de los amigos**. En la misma wifi
   no hace falta emparejar. Para salir del cooperativo, «Back to My Own Business», también en la pausa.
8. **Internet: decidido, con un servidor de salas y un código**, en vez de la conexión directa de la
   fase 2, y **en la propia baliza**: no hay líneas aparte para jugar por internet, solo `ENTER FRIEND CODE` (apartado 15). La
   cuenta de Cloudflare es aparte (`servidor/LEEME.md`).
9. **Pruebas: resuelto.** Hay dos gafas para probar.
10. **Textos de la baliza: decidido**. `SEND HELP BEACON` / `REMOVE HELP BEACON` y
    `DETECT LOCAL FRIENDS`. Los avisos los he propuesto yo; están todos juntos en `src/world/help_signal.h` (`help_text`).
11. **Sonido de la baliza:** *puesto, el pitido en morse del juego* (apartado 13), porque las voces de socorro no valen.
12. **¿Flecha en la brújula hacia el amigo?** *Puesta, para todos* (apartado 21).
13. **Cómo se llega al amigo: decidido, viajando desde el mapa**. Los avisos del viaje son
    propuesta mía, en `help_text`; `BACK TO MY OWN BUSINESS` está decidido.

## 11. Siguiente paso

**Referencia de diseño:** [FO3WithMe](https://github.com/Marcm2003/FO3WithMe), cooperativo para el Fallout 3 de PC (GPL-3.0, alfa).
Solo se consulta, sin copiar código: se engancha al ejecutable de Windows y su licencia obligaría a la nuestra. De ahí conviene
tomar para el mundo en directo: mandar siempre el estado final («X está abierta») y nunca el cambio, comparar una huella del mundo
cada pocos segundos y corregir lo que no case, y mirar sus fallos ya vistos (`docs/ROADMAP.md`): cuerpos que caen en sitios
distintos, enemigos de lista que no son los mismos para los dos y muñecos que resbalan sin andar.

Probar con las dos gafas el viaje a la partida del amigo (apartado 14); de paso se prueba la baliza. Si convence, lo siguiente es
que el mundo del anfitrión se mueva también para el invitado: personajes y puertas en directo. Después, pelear juntos.
Todo eso se puede hacer en la misma wifi, sin esperar a la fase 2, para la que hacen falta las decisiones 2 y 8.

**Voz e internet.** La voz se puede hacer en la misma wifi sin bibliotecas: sin
comprimir son unos 32 kB por segundo. Falta el permiso del micrófono y que el mezclador admita sonido por trozos. Por internet,
lo de ahora ya es directo entre gafas; faltan encontrarse a través de los routers y cifrar, que es la fase 2.

**Por internet, hecho con un servidor de salas** (apartado 15), a partir de un ejemplo,
[Strikers-Quest-MR](https://github.com/LanceSweatpants/Strikers-Quest-MR). Solo se ha mirado cómo lo plantea; no se ha copiado código.

## 12. Fase 1, la sala de prueba: qué hay y cómo se prueba

**Qué hace.** Dos gafas en la misma wifi se encuentran solas, una de **anfitrión** y otra de **invitado**, y cada una ve a la
otra con cuerpo, cabeza, manos, dedos, pistola, andando y agachada. Sin partida: no se comparten puertas, objetos ni
personajes. Los dos llevan el mismo cuerpo (el personaje del juego, con el mono del Refugio).

**Manda el anfitrión:**

- Él elige la celda. El invitado no escribe ninguna: espera a oscuras y, al encontrarle, carga la suya y aparece a su lado.
- Si el anfitrión cruza una puerta a otra celda, el invitado carga esa y va detrás. El invitado no puede cruzarlas: vibra el
  mando y el cartel lo dice.
- Si al anfitrión se le cierra la app y vuelve a entrar, el invitado va otra vez a su lado. Con un corte de wifi, no: al
  volver, cada uno sigue donde estaba.
- Dos anfitriones o dos invitados no se unen, y el cartel de los dos dice por qué. A un tercero se le dice que ya están con
  otro. También se avisa si no casan la versión o los datos.

**Pasos con dos gafas**, con la misma versión y en la misma wifi:

1. En las dos: título > Settings > Data > Tests.
2. Unas: escribir la celda (`Vault101d` de fábrica) y **«Co-op test: host (your friend comes to this cell)»**.
3. Las otras: **«Co-op test: guest (go to the host's cell)»**. Da igual cuál entre primero.
4. Mirar que se ven, que el invitado aparece al lado, y que le sigue cuando el anfitrión cruza una puerta a otra celda.
5. Quitarse unas gafas unos segundos y volver; luego salir y entrar con cada una.

Si no se encuentran, el cartel enseña la dirección de cada una: se escribe la de la otra en «Friend's address» (basta en
una). Hay routers que no dejan hablar a los aparatos entre sí (las redes de invitados, casi siempre).

**Con unas solas gafas**, el PC hace del otro (`-` avisa a toda la red; con una dirección, solo a esa):

- Gafas de anfitrión: `f3info red amigo invitado <ip|->`
- Gafas de invitado: `f3info red amigo anfitrion <ip|-> <segundos> <Data> Vault101d Vault101a` (cambia de celda cada 40 s)

**Se da por buena si:** 10 minutos sin cortes, a 72 fps y con movimiento suave.

| Pieza | Qué hace |
|---|---|
| `src/net/protocol.*` | Los paquetes: 93 bytes por postura, y 134 por los dedos de las dos manos sin mandos (`kHands`, 15 veces por segundo, desde la 3.2; las de antes los tiran). Lo que llega mal se tira entero. Versión 3: nombres y el mundo a trozos |
| `src/net/pose_track.*` | Movimiento suave: pinta con 0,1 s de retraso y mezcla posturas |
| `src/net/link.*` | Encontrarse (aviso por UDP al puerto 28712), papeles, 30 posturas por segundo, cortes y vueltas |
| `src/net/follow.h` | Cuándo tiene el invitado que cargar la celda del anfitrión o ponerse a su lado |
| `src/world/friend_body.*` | De la postura que llega al cuerpo, con la cabeza a donde mira |
| `android/remote_player.*` | Todo eso en las gafas, y el cartel |
| `tools/f3red.cpp` | `f3info red prueba`, `amigo`, `foto`, `hueco` y `coste` |

**Comprobado en el PC** (`f3info red prueba`, con enlaces de verdad dentro del PC): el invitado espera, va a la celda, sigue
al anfitrión aunque cambie dos veces seguidas y vuelve tras un corte o un cierre de cualquiera de los dos. Dos programas del
mismo PC se encuentran solos por el aviso a la red, y la primera versión y esta se dicen que no casan. También los
papeles repetidos, el tercero y una celda que no se puede cargar. Con una wifi mala simulada (15 % de pérdidas y hasta 0,12 s
de retraso de más) el otro se aparta de su sitio 1,3 cm de media y 3 como mucho. Son 35 piezas y 13.355 triángulos.

**Comprobado en unas gafas**, con la primera versión, sin papeles, y el PC de amigo (24 de diciembre de 2026, según la sesión
coordinadora): 2 min 40 s seguidos sin cortes, 4.782 posturas en las gafas y 4.807 en el PC sin perder ninguna, 8-33 ms de
ida y vuelta, y mediana de 71 fps (mínimo 62,5 en un tramo de 10 s). Al cerrar la app, el PC lo supo.
No se llegó a los 10 minutos de la fase 1.

**Sin comprobar [S]:** que dos gafas se encuentren solas por el aviso (en esa prueba se escribió la dirección), y todo lo de
los papeles en las gafas: la espera del invitado sin celda, la carga de la del anfitrión, aparecer a su lado, seguirle por una
puerta y en el exterior, y los carteles.

**Permisos nuevos** en el manifiesto, sin preguntas al usuario: `CHANGE_WIFI_MULTICAST_STATE` (oír los avisos) y `WAKE_LOCK`
(wifi sin ahorro de energía mientras dura). Nada sale de la red local, y sin entrar en la prueba no se abre la red.

## 13. La baliza de ayuda: qué hay y cómo se prueba

**Qué hace.** La señal, en la misma wifi y cada uno en su partida. Entrar en la del amigo es el apartado 14.

- **`SEND HELP BEACON`** (pausa). Emite el nombre del jugador, su mundo o celda y su posición, y se sigue jugando. Se actualiza
  cada medio segundo. Con ella puesta, la línea es `REMOVE HELP BEACON`. Antes de tener nombre (el nacimiento) no se puede.
- **`DETECT LOCAL FRIENDS`** (pausa). Busca 4 segundos y lo dice con un mensaje del juego, también si no hay ninguna. Después
  solo sigue las encontradas, hasta 4. Una baliza puesta más tarde no sale sola: hay que volver a buscar.
- **En el mapa del Pip-Boy**, mundial y local, sale la antena de los avisos de radio del juego y «*nombre*'s help beacon». Si
  el amigo está en un interior, en el mundial va en la puerta de la calle; en el local, en la puerta que lleva hacia él.
- **En la radio**, la primera, «*nombre* Emergency Frequency». Al sintonizarla suena un pitido en morse, y los subtítulos (los
  generales, si están puestos) dicen «SOS. This is *nombre*. Requesting help.».
- **Si está en un mapa que no se comparte** (Point Lookout, el Pitt...), se dice, no hay marca y la emisora se queda. En la lista
  del mapa mundial sigue saliendo, con «(not on this map)», porque se puede viajar igual.
- **Si se quita la baliza**, marca y emisora desaparecen al momento; **si se deja de oír, a los 10 segundos**. Si se estaba
  oyendo, vuelve la emisora de antes. Nada de esto se guarda en la partida.
- Si no casan la versión o los DLC, se dice, y no se marca nada.

**El sonido [C].** `VOCRadioDistressSignal01` a `03` no valen: son la voz de un personaje del juego, Bob Andersteen, que dice su
nombre y habla de su familia y su hijo enfermo. En su lugar suena `UIRadioBeacon01`, también de la copia del jugador: 8,7 s de
morse que descifrados dan «CQ CQ CQ K», una llamada general. No es literalmente un SOS; eso lo dice el subtítulo. Al encontrar
y perder la señal suenan `UIRadioSignalFound` y `UIRadioSignalLost`, los del juego.

**Pasos con unas gafas y el PC** (`-` avisa a toda la red; con una dirección, solo a esa):

1. El PC pide ayuda y las gafas buscan. Cambia de sitio cada 40 s y, al acabar, quita la baliza:
   `f3info red baliza lanzar - 200 <Data> Alice MegatonWorld,0,0 MegatonCratersideSupply DLC4Pointlookout`
2. En las gafas, con una partida: pausa > `DETECT LOCAL FRIENDS`. Mirar el mensaje, el mapa y la radio.
3. Al revés: pausa > `SEND HELP BEACON`, y en el PC `f3info red baliza buscar - 120 <Data>`, que escribe dónde la ve.

**Con dos gafas**, cada una en su partida: unas lanzan, las otras detectan. Si no se encuentran, se escribe la dirección de la
otra en «Friend's address» (title > Settings > Data > Tests), como en la sala.

| Pieza | Qué hace |
|---|---|
| `src/net/udp.*` | El UDP que comparten la sala y las balizas |
| `src/net/beacons.*` | Lanzar, buscar, seguir y perder balizas. Dos paquetes en `protocol.*` |
| `src/world/help_signal.*` | Las líneas de la pausa, los avisos y todos los textos |
| `src/world/world_player.cpp` | La marca, de puerta en puerta hasta la calle, y la emisora |
| `src/world/player_menus.cpp`, `pipboy_view.cpp` | Que salgan en la pausa, el mapa y la radio |
| `android/main.cpp`, `game_vr.cpp`, `VrActivity.java` | Lo mismo en las gafas, y oír los avisos de la red solo mientras hace falta |
| `tools/f3baliza.cpp` | `f3info red baliza prueba`, `lanzar` y `buscar` |

**Comprobado en el PC.** `f3info red baliza prueba <Data> [carpeta]` monta partidas de verdad y pasa por lanzar, detectar,
moverse, entrar en un interior, irse a otro mapa, quitar, perder la conexión, dos amigos a la vez, cargar otra partida, y
versión o DLC distintos. La partida guardada con una señal encontrada, y oyéndola, es igual byte a byte que sin ella (salvo la
cabecera, que no se compara: lleva la fecha). Dos programas separados se encuentran por el aviso a la red.
`f3info partida ... 4000 --hasta MS16` da lo mismo que antes.

**Sin comprobar [S]:** todo en las gafas. Sobre todo, que dos gafas se oigan por el aviso a la red, cómo se ven los mensajes y
la marca, el volumen del pitido, y que buscar o emitir no baje los fps.

**Límites:** al quitarse las gafas la app se para y la baliza deja de emitir; a los 10 segundos el amigo la pierde y tiene que
volver a buscarla. Cualquiera en la misma wifi con F3Quest puede ver la baliza: no hay lista de amigos.

## 14. Viajar a la partida del amigo: qué hay y cómo se prueba

**Qué hace.** Quien ha encontrado la baliza viaja desde el mapa a la partida de su amigo, con su personaje o con el del online. Los dos se ven
con cuerpo, cabeza y manos, cada uno con su cara, su ropa y su arma. **Lo que gana y coge allí se lo queda el personaje con el que va.** El invitado recibe los cambios de las puertas normales y de los combatientes cercanos del anfitrión.
El visitante pelea junto al anfitrión. La meta es una **alpha jugable en la 0.9**.

### Con quién se va (1.5.1)

Al elegir una baliza, en el mapa o en la lista de las públicas, el cuadro de mensajes del juego pregunta con quién (`help_text::who`):

- **El de la partida** (`Bob, level 8`): va tal como es, sin hacer ninguna ficha, y vuelve a su partida con lo que ha ganado y gastado: objetos,
  experiencia, karma. Las misiones, el mundo y los delitos de casa no cambian. Se guarda en su partida durante la visita y al volver.
- **El del online** (`Lone, level 3 (traveler)`, o `New traveler` si aún no hay): el del apartado siguiente. La partida propia no cambia.
- **`Cancel`**: no se va. Si la baliza era pública, se deja libre el sitio.

`GameWorld::ask` enseña el cuadro sin que se enteren los guiones. `HelpSignal::askWho`, `leaveFor`; `FriendVisit::travel(..., own)`.

### El personaje del online (1.5)

Decidido: cada uno tiene un personaje solo para visitar, que sube de nivel en todas las partidas en las que entra y
conserva lo que gana. No guarda nada más que lo suyo.

- **La primera vez** se hace al llegar, con los menús del juego: nombre, cara, S.P.E.C.I.A.L. y tres habilidades. Empieza en el nivel 1
  con el mono del Refugio 101, el Pip-Boy, la pistola de 10 mm, 48 balas y 5 estimulantes. Mientras lo hace no va detrás del anfitrión.
  Si se corta a medias no se guarda, y la próxima vez se empieza otra vez.
- **Qué se guarda:** nombre, cara, sexo, estadísticas, nivel, ventajas, efectos, karma, notas leídas, y lo que lleva y lleva puesto. Ni mundo,
  ni misiones, ni delitos. Es el fichero `online/personaje.f3q`, aparte de las partidas (no sale en Load), de menos de 1 kB al empezar.
- **Cuándo:** nada más hacerlo, cuando cambia lo que lleva, cada 10 segundos si ha cambiado algo, y al volver, también tras un corte
  o al caer (vuelve vivo).
- **La partida personal**, si se va con este, se guarda al irse y vuelve igual byte a byte.
- `GameWorld::onlineGame`, `newcomerGame` y `makeHero`; `FriendVisit::hero` y `keepHero`.

### Cómo se ve al otro (1.5)

`net/look.h`: raza, sexo, pelo, ojos, cara, ropa y arma, en un recado al encontrarse y cada vez que cambia algo. Las gafas montan ese
cuerpo en un hilo y suben una textura por fotograma. Con una versión anterior, que no lo manda, se ve con el cuerpo propio.

### El escenario del anfitrión (1.5)

`net/scene.h`: lo que cambian los guiones después de llegar el invitado también lo ve él. Animaciones (`PlayGroup`: la entrada de Megatón,
puentes, compuertas, maquinaria), lo que aparece, desaparece o se mueve, lo que un guion coloca, lo que se rompe por etapas (coches), los
sonidos con sitio y Megatón destruido en el horizonte. Lo de antes de llegar ya venía en el mundo.

### Pelear juntos (0.9, en pruebas)

**Decidido** (24 y 25 de diciembre de 2026):

1. El visitante solo puede herir a quien ya es enemigo del anfitrión, o pelea con él o con sus compañeros.
2. Los disparos de uno no hieren al otro. La experiencia de cada enemigo que cae es para los dos.
3. Con un menú delante, al visitante no le atacan ni le hacen daño. Lo que ve se sigue moviendo.
4. **Si lo tumban, vuelve a su partida**, vivo, con la salud que tenía al irse y con lo que llevaba. La baliza sigue puesta y puede volver.

Si muere el anfitrión, es una muerte normal: carga su última partida, y el visitante vuelve a la suya.

**Con qué se pelea.** Armas de fuego y de energía, golpes, granadas, minas y lanzamisiles, con las habilidades, las ventajas y el estado del arma de
cada uno. El visitante no usa V.A.T.S.; si lo usa el anfitrión, el mundo se para para los dos.

**Cómo va** (`src/world/combat_visit.cpp`, protocolo 7):

- Manda el anfitrión: en sus gafas piensan, pegan y mueren los enemigos. Diez veces por segundo envía hasta 36, primero los que pelean y los
  cercanos: sitio, giro, salud, acción, arma, partes perdidas y si queda ceniza. Y hasta 7 disparos, para verlos y oírlos. Como mucho, 1.179 bytes.
- El visitante apunta y golpea sobre su copia, y cuenta lo que ha hecho: con qué, por dónde y a quién le ha dado. El anfitrión mira que
  esté donde dice, que el arma dispare a ese ritmo y que sea un enemigo, y hace el daño. Si el enemigo se ha movido un poco entretanto, el tiro va con él.
- Granadas, minas y explosiones se ven en los dos sitios, y el daño lo hace el anfitrión.
- Los que aparecen a media visita también le salen al visitante, y los de las listas por nivel son los mismos en las dos partidas.

**Comprobado en el PC,** con dos mundos por la red local, y otra vez perdiendo el 10 % de los paquetes y con hasta 80 ms de retraso en cada sentido:
`f3info red visita enemigos <Data> SuperDuperMart` y `SpringvaleSchool01`, y con `mala` detrás. Pasa por todo lo de arriba, incluido caer y volver a entrar.
`red prueba` mira que la basura no pase. Sin cooperativo, el combate y la partida automática dan lo mismo que antes.

**Sin comprobar [S]:** nada de esto se ha visto en dos gafas. Sobre todo: que los golpes con la mano se noten bien, los fps en una pelea grande y el
tráfico por internet.

**Límites:** solo hay un visitante. Sus balas y golpes no rompen objetos; sus explosiones, sí. Los perdigones de su escopeta se reparten otra vez en la partida del anfitrión, así
que pueden no dar justo donde los ve.

1. **Ir.** Pip-Boy > World Map > la baliza del amigo > `Travel`, y otra vez para confirmar. Vale desde un interior y aunque el
   amigo esté en otro mapa. No se puede con enemigos cerca. La partida propia se guarda sola antes de salir.
2. **Si el amigo no puede en ese momento** (un menú, una conversación), se sigue jugando y se entra en cuanto acabe.
3. **Allí.** Se aparece a su lado y se va detrás de él: si cruza una puerta a otro sitio o hace un viaje rápido, sale la carga y se
   le sigue. Las puertas a otro sitio no se cruzan solo. Si el anfitrión abre o cierra una puerta normal sin cambio de zona, el invitado recibe el
   cambio por el mismo canal fiable que los objetos. Las que abre o cierra el visitante cambian también en la partida del anfitrión
   (ver «Puertas y ordenadores»). Las que mueve un guion, desde la 1.5 (arriba).
4. **Coger y dejar cosas.** Con `A`, como siempre: objetos sueltos, contenedores y muertos. Lo que se coge desaparece de la partida
   del amigo, y lo que se deja o se suelta se queda en ella: así se pueden pasar cosas el uno al otro. Si los dos van a por lo
   mismo, se lo queda uno solo. Robar quita karma, como en el juego, pero no hay testigos.
5. **Lo que se queda en su partida:** objetos de misión, llaves, notas y los que tienen guion o nombre propio en los datos, para no
   estropearle las misiones. Sale `This has to stay in your friend's game.` Tampoco se abren las cajas cerradas con llave, hasta
   que las abra el amigo; las puertas, sí.
   **Oír a los personajes (2.4).** Lo que le dicen al anfitrión, y lo que hablan entre ellos, suena también en las gafas del invitado: desde donde está
   quien habla, con el movimiento de labios, los gestos y el subtítulo (según las opciones de cada uno; a más de 57 m no sale). Si el anfitrión pasa una
   frase con `A`, se calla para los dos. Las respuestas las elige solo él, y no se ven. Por la red va qué frase es (`SceneNews::kSay` y `kHush`, 48 y 38 bytes),
   nunca el texto ni el audio; el servidor y el protocolo no cambian, y las versiones anteriores tiran esos avisos. Hace falta la 2.4 en las dos
   gafas. No llegan: lo que se dice mientras el invitado carga un sitio, el principio de una frase ya empezada, ni las holocintas y la radio, que son de cada uno.
   Se prueba con `f3info red visita voces <Data> [mala]`. Sin comprobar: el sonido en dos gafas.
   **Comerciar (2.5).** Al mirar a un comerciante sale `Trade with ...`; con `A` se abre su tienda, sin pasar por la charla. Cada uno compra con
   sus chapas y a su precio (su Trueque y sus ventajas), y lo que vende sale de la misma caja para los dos. Comercia quien pueda abrir la
   tienda en ese momento, con las condiciones de los datos (`GameWorld::sells`). Nada cambia de manos hasta que contesta el anfitrión: un
   corte no cuesta chapas ni objetos. Hace falta la 2.5 en las dos gafas; con una anterior, no pasa nada al pulsar. A un desconocido hay
   que darle permiso, como para coger. No está: que le reparen cosas al invitado, ni los médicos. Se prueba con `f3info red visita comercio <Data>`.
   **Puertas y ordenadores (2.6.5).** El visitante abre y cierra puertas en la partida del anfitrión, y usa sus ordenadores: lo que
   desbloquea o apaga (puertas, torretas) cambia allí y se queda así.
   - Puerta con llave: vale la llave de cualquiera de los dos. Si no hay, la fuerza el visitante con sus ganzúas y su habilidad, y la experiencia es
     suya. Si la atasca, solo se le atasca a él. A otro sitio se sigue yendo detrás del anfitrión, pero la puerta ya queda sin llave para él.
   - Ordenador: lo piratea el visitante con su Ciencia. Las condiciones y los guiones los lleva el anfitrión, que dice qué opciones se ven; el texto sale de
     los datos de cada uno. Cada uno puede tener el suyo abierto. Las notas van al Pip-Boy del anfitrión.
   - Un guion no corre mientras el anfitrión tenga un menú o una conversación (`Your friend is busy`): su mundo está parado. Lo que un guion solo avisa le
     sale a quien ha tocado; si pide elegir, elige el anfitrión.
   - Un desconocido abre las puertas sin llave; para cerraduras y ordenadores hace falta el mismo permiso que para coger. La visita de Live Report sigue siendo
     de solo mirar.
   - Por la red va un aviso nuevo, 0xF8 (`net/use.h`); el protocolo y el servidor no cambian. Hace falta la versión nueva en las dos gafas.
   - No está: cajas y cajas fuertes con llave, ni botones e interruptores de pared (ACTI), como el de la puerta de Megaton.
   Se prueba con `f3info red visita puertas <Data>`. Sin comprobar en las gafas.
6. **Lo que no se puede de visita:** hablar, agarrar con la mano (el grip), esperar, guardar ni cargar.
   No se muere: ver «Pelear juntos».
7. **Volver: pausa > `BACK TO MY OWN BUSINESS`.** Se vuelve a la partida propia, donde se estaba y tal como estaba. Lo
   ganado es del personaje con el que se ha ido: el propio lo trae, y el del online se lo guarda. La puede elegir también el anfitrión. En
   los dos casos se quita la baliza. La partida propia se guarda sola al irse.
8. **Si se corta la wifi** 10 segundos, o el anfitrión carga otra partida o cierra el juego, el invitado vuelve solo. Tras un corte
   la baliza sigue puesta, y se puede volver a entrar.

En la partida del anfitrión solo cambia lo que el invitado coge o deja, y puede seguir jugando, peleando y guardando. Solo entra un invitado a la vez.

**Pasos con dos gafas**, con esta misma versión, los mismos DLC y en la misma wifi, cada una en su partida:

1. Unas: pausa > `SEND HELP BEACON`. Otras: pausa > `DETECT LOCAL FRIENDS`.
2. Las otras: Pip-Boy > World Map > la baliza > `Travel` dos veces. Mirar la carga, que se aparece al lado y que se ven bien.
3. El anfitrión cruza una puerta, sale al Yermo y hace un viaje rápido. Mirar que el invitado va detrás.
4. El invitado coge algo del suelo y algo de un contenedor: a los dos les desaparece. Luego suelta algo suyo y lo coge el anfitrión.
5. El invitado: pausa > `BACK TO MY OWN BUSINESS`. Mirar que está donde estaba, con sus cosas y lo que ha cogido.
6. Repetir, y esta vez que la elija el anfitrión. Y otra, quitándose unas gafas más de 10 segundos.

| Pieza | Qué hace |
|---|---|
| `src/net/link.*`, `protocol.*` | Pasar el mundo a trozos de 1.000 bytes: el invitado pide los que le faltan |
| `src/world/friend_visit.*` | La puerta del anfitrión, y llamar, esperar, entrar, seguir y volver |
| `src/net/link.*` (recados), `deal.*` | Los avisos de objetos: llegan todos, una vez y en orden, aunque se pierdan paquetes |
| `src/net/look.*`, `scene.*` | Cómo es el otro, y lo que cambia en el escenario |
| `src/world/friend_items.*` | El trato: el invitado pide y el anfitrión, que es quien manda, lo quita de su mundo y se lo da |
| `src/world/savegame.cpp` | `GameWorld::visitGame`: el mundo de la partida del amigo con el personaje elegido. `carryHome`: la partida propia con el personaje de la visita (sección `BACK`) |
| `src/world/game_world.cpp`, `quest_runtime.*`, `combat.cpp` | El mundo quieto: ni guiones, ni horarios, ni combate |
| `src/world/help_signal.*`, `player_menus.cpp`, `pipboy_state.cpp` | El viaje en el mapa, la línea de la pausa y los avisos |
| `android/main.cpp`, `remote_player.*`, `game_vr.*` | La carga, el cuerpo del amigo en la partida y las puertas |
| `tools/f3visita.cpp`, `coop_player.h` | `f3info red visita prueba <Data>`, `objetos <Data> [viajero]`, `personaje <Data>`, `voces <Data>` y `quietos <Data> <celda>`; `f3info red foto <Data> <salida> [NPC arma ropa...]` pinta al otro |

**Comprobado en el PC.** `red visita prueba` monta tres partidas de verdad y pasa por todo lo de arriba: viajar, verse, seguir al
amigo a una tienda, a Point Lookout y al Yermo, volver desde cada lado, el amigo ocupado, cortes, un tercero, enemigos cerca y un
mundo que llega dañado. Si no se ha tocado nada, a la vuelta la partida propia es igual byte a byte (salvo la cabecera, que lleva la fecha), y en la del
anfitrión no queda el nombre del invitado. `red visita quietos` lo mira con el combate de verdad. `red prueba` pasa 300 kB
perdiendo uno de cada cuatro paquetes en 2 o 3 segundos; el mundo de una partida en Megatón ocupa 14 kB.
`red visita objetos` coge, saca, mete, suelta y gasta cosas en una tienda de Megatón, con los dos a por lo mismo, cortes en plena
entrega y la app cerrada a media visita. Acaba con 400 movimientos al azar entre los dos, con cortes: no se pierde ni se duplica nada.
Sin cooperativo, todo da lo mismo que antes: `f3info partida ... 4000 --hasta MS16`, `sistemas` y las 42 imágenes de `pantallas`.

**Sin comprobar [S]:** nada de esto se ha visto en las gafas. Sobre todo: la pantalla de carga de ida y de vuelta, el cuerpo del
amigo dentro de la partida, los fps con él delante, aparecer bien a su lado, y seguirle por el Yermo.

**Límites:**

- De visita, el mapa y las misiones del Pip-Boy son los del amigo; el inventario, el del personaje con el que se va.
- Lo que cambie en el mundo del anfitrión después de llegar, salvo personajes, lo que dicen, objetos, puertas y lo del escenario (arriba), no lo ve el invitado hasta que vuelva a entrar.
- Si el anfitrión sale sin guardar, o carga una partida de antes, recupera lo que se llevó el invitado, que también lo tiene.
- Si la conexión se corta para siempre justo entre que llega un objeto y su acuse de recibo (centésimas), se queda en los dos sitios.
- Lo que el anfitrión mueve con la mano, el invitado lo ve donde estaba.
- Hace falta que las dos gafas tengan esta versión: las anteriores avisan de que no casan.

## 15. Por internet, con un código: qué hay y cómo se prueba

**Qué hace.** La misma baliza y la misma visita, entre dos casas. Las dos gafas entran en una sala de un servidor nuestro
(`servidor/`, en Cloudflare), que pasa a cada una lo que dice la otra. **En marcha desde el 24 de diciembre de 2026;
los pasos están en [servidor/LEEME.md](servidor/LEEME.md).** Sin su dirección en `servidor/direccion.txt`, el APK sale solo con la wifi, como antes.

1. **Quien pide ayuda:** pausa > `SEND HELP BEACON`. Sale para la wifi y para internet a la vez. Un aviso dice el código, de cinco
   letras, y se ve también en la pausa, al lado de `REMOVE HELP BEACON`. Cambia cada vez que se pone.
2. **El amigo:** pausa > `ENTER FRIEND CODE`, y lo escribe con el teclado del nombre del personaje. La baliza le sale en el mapa y
   en la radio. A partir de ahí todo es como en los apartados 13 y 14.
3. **Si no hay internet,** se avisa, la baliza sigue para la wifi y el código sale solo cuando vuelva la conexión.
4. **Un corte** se arregla solo si dura menos de 10 segundos. Si dura más, el invitado vuelve a su partida, y con el mismo código puede
   volver a entrar mientras la baliza siga puesta.
5. Cabe un amigo por código. Si están los dos en la misma wifi, se habla por la wifi aunque se use el código.
6. **Directo si se puede** (decidido el 24 de diciembre de 2026, porque lo jugará mucha gente). El servidor presenta a las
   dos gafas y, si los routers dejan, se hablan sin él: menos retraso y el límite gratuito casi no se gasta. Si no dejan, o se corta, sigue por
   el servidor sin que se note. No hay nada que elegir.

Los textos nuevos son propuesta mía, menos el código en la baliza y `ENTER FRIEND CODE`, ya elegidos. Están en `help_text`.

| Pieza | Qué hace |
|---|---|
| `servidor/salas.js` | Las salas: quién entra, y pasar los mensajes |
| `src/net/relay.*` | Entrar, volver tras un corte y juntar lo que sale en unos 20 mensajes por segundo |
| `src/net/direct.*` | La conexión directa: saber la dirección de fuera (STUN de Cloudflare), escribirse a la vez y vigilar que siga |
| `src/net/seal.*` | Cifrar lo que va directo: ChaCha20-Poly1305, según la norma RFC 8439. Cada lado da su clave al otro por la sala, nueva en cada sala |
| `src/net/udp.*` | El amigo de internet es una dirección más: la baliza y el enlace no cambian |
| `android/java/.../RelaySocket.java`, `relay_android.*` | La conexión segura, con lo que trae Android, en hilos aparte |
| `src/world/help_signal.*`, `player_menus.cpp`, `game_vr.*` | El código en la pausa, los avisos y el teclado |
| `tools/f3internet.cpp`, `relay_pc.*` | `f3info red internet prueba`, `servidor` y `coste` |

**Comprobado en el PC.** `red internet prueba` pasa por el código, códigos malos, un tercero, la visita con objetos, cortes de cada lado,
medio segundo de ida y vuelta, el servidor caído y basura en la sala. `red internet directo` prueba siete parejas de
routers de mentira y, en plena visita, que caiga el servidor, que se corte lo directo, que cambie la dirección, y paquetes repetidos o cambiados.
Con dos routers corrientes va directo y sin gastar mensajes; con uno de los que dan un puerto distinto a cada destino (operadoras de móvil,
empresas), por el servidor si el otro es corriente. `red internet servidor` hace lo principal con `salas.js` de verdad, en
`local.mjs`. `Prueba.java` pasa la conexión de las gafas contra lo mismo, y rechaza certificados falsos, caducados y de otro sitio.

**Lo que le cuesta al anfitrión.** `red internet coste`, en el PC: seguir al amigo y hablar con él, 0,004 ms por
fotograma (a 72 fps hay 13,9); preparar la partida cuando entra, 0,4 ms una vez, con una partida nueva; posar su cuerpo, 0,06 ms. Pintarlo son
35 piezas y 13.355 triángulos más, como otro personaje cerca. Las gafas son más lentas que el PC y ahí no está medido.

**Al ir directo, cada uno puede ver la IP del otro.** Va cifrado, y el servidor no guarda las claves, pero pasan por él.

**Con el servidor de Cloudflare de verdad,** desde un solo PC: `red internet servidor`, directo y por el servidor, y `Prueba.java`, todo bien. Ida y vuelta por
el servidor, 100 ms.

**Sin comprobar [S]:** la conexión directa entre dos casas de verdad, que el plan gratuito dé para lo calculado, el teclado del código visto en las
gafas, y los fps del anfitrión con el amigo delante.

## 16. Balizas públicas: qué hay y cómo se prueba

**Qué hace.** Pedir ayuda a cualquiera, sin dar un código, y ver quién la pide.

1. **Quien pide ayuda:** pausa > `SEND PUBLIC BEACON`. Avisa de que se verán su nombre, nivel y sitio, y de que quien venga puede ver su IP.
   En la pausa, al lado de `REMOVE HELP BEACON`, pone `PUBLIC`.
2. **Quien quiere ayudar** abre `PUBLIC BEACONS` desde la pausa. Aparecen el nombre, el nivel y el lugar de la baliza seleccionada.
   Los amigos que se han guardado mutuamente salen primero con la marca `FRIEND`. Dentro de cada grupo se conserva el orden del servidor.
   **Y** actualiza la lista sin salir, también si ha fallado la conexión. Mientras se busca, otra pulsación de Y no reinicia la solicitud.
   **A** responde a la baliza seleccionada y permite viajar desde el mapa. **B** vuelve a la pausa.
   Solo se muestran salas disponibles con los mismos datos del juego y protocolo.
3. **Coger cosas, con permiso.** En la pausa del que ha pedido ayuda, `VISITOR CAN TAKE ITEMS` empieza en `NO`: el visitante no coge nada ni abre
   contenedores, aunque sí puede dejar cosas en el suelo. Si lo intenta, se avisa a los dos. El permiso es de ese visitante, no del siguiente.
4. **Echar:** `BACK TO MY OWN BUSINESS`, como siempre. **Bloquear:** `BLOCK <nombre>` lo echa y no vuelve a entrar en las balizas públicas de
   ese jugador, ni él en las suyas. En la lista, `UNBLOCK ALL PLAYERS` los perdona a todos.
5. Quien entra y no viaja en 3 minutos deja el sitio libre.

Con los códigos de amigo no cambia nada: el amigo coge cosas sin pedir permiso.

**Contra abusos.** Hasta que empieza la visita no se dan las direcciones: nadie recoge la IP de otro solo con mirar la lista. Tres balizas públicas
como mucho desde la misma casa, y 300 por lista. Nombres sin caracteres raros y cortos. **Lo que no hay:** filtro de palabras en los nombres, ni forma de
denunciar a nadie. Y el bloqueo va por un número al azar guardado en las gafas: quien borre los datos de la app puede volver.

| Pieza | Qué hace |
|---|---|
| `servidor/salas.js` | La ficha de cada sala, y `Board`: la lista de cada versión y juego de datos |
| `src/net/public_list.*` | Pedir la lista y leerla |
| `src/net/relay.*` | Enviar la ficha si cambia (cada 10 s como mucho), y no dar direcciones antes de tiempo |
| `src/world/help_signal.*` | Permiso, echar, bloquear y guardar los bloqueados (`cooperativo.txt`, en los datos de la app) |
| `servidor/prueba/publicas.mjs` | La lista y los abusos, contra el servidor en marcha |

El protocolo subió a 5 (ahora es el 7): hay una respuesta nueva, «no tienes permiso».

**Comprobado en el PC.** `red internet publicas` pasa por la pausa de los dos: la lista, el permiso, bloquear, el que no viene y el fichero de
bloqueados. `publicas.mjs`, contra `local.mjs` y contra el motor real de Cloudflare en local (`wrangler dev`). Con el servidor ya subido, `red internet servidor`
pone una, la elige en la lista y bloquea. **Sin comprobar [S]:** en las gafas.

## 17. La pausa, la señal de wifi y el nombre de Meta

**La pausa** (y las balizas, los amigos y la muerte) se pinta con la letra del juego, leída de la copia del jugador (`src/world/pause_view.*`):
960 × 760 puntos en vez de 384 × 256, a 1 m en vez de a 0,6 y con 0,97 m de ancho en vez de 0,5. Si faltan las letras, sale el panel de texto de
antes. `f3info red internet pausa <Data> <salida>` la dibuja en el PC.

**La señal de wifi** va delante de lo que usa internet. `DETECT LOCAL FRIENDS` (antes `DETECT FRIEND BEACONS`) no la lleva: busca solo en la red
local, y lo explica al elegirla. `SEND HELP BEACON` sale a la vez para la red local y para internet.

**El nombre de Meta.** Con el amigo en la partida, `SHARE MY META NAME` pide el nombre con el teclado (la primera vez), lo guarda en
`cooperativo.txt` y se lo enseña al otro, que ve un aviso y lo tiene en la pausa mientras dura la visita; si está en los amigos guardados, también
ahí. Volver a elegirla sirve para corregirlo. No sale nada sin pedirlo, ni en la lista pública ni en la ficha de la sala. Va como un recado más
(`kMetaTag`), así que el protocolo sigue siendo el 7: la 1.2 lo descarta. La app no agrega a nadie (y su propio chat de voz llegó en la 1.8, apartado 18): seguirse y llamar se hace en
el menú de las gafas. El botón oficial de agregar amigos pide la biblioteca cerrada de Meta y registrar la app.

**Sin comprobar [S]:** en las gafas, y que la llamada de Meta siga sonando con el juego abierto.

## 18. El chat de voz (1.8)

En la pausa, con el amigo en la partida, `VOICE CHAT` y, encendido, `MICROPHONE` y cómo lo tiene el otro. Solo se oyen cuando los dos lo
han encendido; hasta entonces no se abre ningún micrófono ni se envía nada. Con un amigo (misma wifi, código o amigo guardado) se
recuerda para la próxima visita (`~voice` en `cooperativo.txt`); con un desconocido de las balizas públicas hay que encenderlo cada vez.
Android pide el permiso del micrófono la primera vez; sin él se oye al otro igual.

- **`src/net/voice.*`**: 16 kHz, mono, tramos de 20 ms en ADPCM (4 bits por muestra, código propio). `VoiceSender` detecta cuándo se habla
  (callado no envía nada), iguala el volumen y repite en cada paquete el último tramo del anterior. `VoicePlayer` espera 60 ms (hasta 160
  si la red va a tirones), disimula lo perdido y salta lo atrasado.
- **La red**: paquetes sueltos `kVoice`, como la postura, por el mismo camino (directo y cifrado, o el servidor de salas, que no ha
  cambiado: van en los mismos mensajes que la postura). Si el chat está encendido se dice con un recado, `kVoiceTag`. El protocolo sigue
  siendo el 7: las versiones anteriores tiran los dos, y al encenderlo con una de ellas se avisa de que el amigo necesita la 1.8.
- **El sonido**: `Mixer::setLive`, desde la cabeza del amigo si está en el mismo sitio y en los dos oídos si no, con el volumen de las voces.
  El micrófono, en `android/audio_android` (AAudio, modo de hablar: las gafas quitan el eco). Con las gafas quitadas se cierra.
- **Pruebas**: `f3info red voz prueba <Data> [salida.wav]`, y con un desconocido por internet en `red internet publicas`.

## 19. Port Dev y Live Report (2.3)

El autor del port lleva una clave en sus gafas (`world/bug_marks.h`); el servidor la comprueba y se lo dice al otro (`here <quién> dev`). De ahí
salen la insignia `[PORT DEV]` en los avisos y los menús y el letrero sobre su cabeza. Nadie más puede llamarse así (`cleanName`, `nameOf`). En la red local no hay
servidor que lo compruebe, y no hay insignia.

- **El modo** (`HelpSignal::devMode`) empieza apagado en cada arranque, y `PORT DEV` solo tiene `DEV MODE`. Apagado, es un jugador como los demás: la clave no sale
  de las gafas (`Relay::dev` vacía), no conecta con `/dev`, no hay insignia ni avisos, y tampoco láser, marcas, mochila ni desfase del cielo. Durante la visita de un Live
  Report no se puede apagar. Con una partida ya empezada, la insignia cambia en la siguiente conexión.
- **Live Report** (`net/desk.h`, `servidor/salas.js`, `Desk`). Con Port Dev jugando, el modo y los `LIVE REPORTS` encendidos, a los demás les sale `LIVE REPORT` en la pausa.
  Pide permiso, abre una sala como la de la baliza (sin avisar a la red local) y ocupa el único sitio. Él lo ve en su mapa y en `PORT DEV`, y puede ir, descartarlo o bloquear a
  ese jugador. Los plazos están en `DESK`: 10 minutos sin ir, 1 si se corta el jugador, 2 si se corta él, 15 entre uno y otro.
- **La visita** es la de siempre con `FriendVisit::lookOnly`: no coge, ni deja, ni pelea, ni le ven los enemigos, y su personaje vuelve como se fue. El chat de
  voz se le enciende a él; el jugador decide. Llega con la mochila (`flyStep`) encendida y con el aspecto elegido en `LOOK AS` (`npcLook`).
- **Lo que se lleva**: el final del registro del jugador (`player_N.txt`) y, por cada marca, cómo está ese objeto en la partida de él (`there`, en `marks.jsonl`). Van como
  recados `Debug`; las versiones de antes los tiran, y por eso no cambia el protocolo.

Se prueba con `f3info red internet portdev <Data>`, y contra un servidor de verdad con `f3info red internet portdev <Data> ws://localhost:8788 <clave>` (`local.mjs` con `F3_FAST=15`). El aspecto se mira con
`f3info body <Data> <salida> --quien MisterBurkeRef`. Sin probar: dos gafas de verdad.

## 20. Salas de tres (3.3)

Al lanzar una baliza el juego pregunta para cuántos es (`HelpSignal::askGuests`). Para uno, todo va como antes. Para dos, la baliza sigue puesta
hasta que la partida se llena, y cuando uno se va su sitio vuelve a quedar libre. Se apaga cuando no queda nadie. Live Report es siempre para uno.

- **Dos visitas en el anfitrión.** `visit_` y `relay_` son la primera plaza; `visit2_` y `relay2_`, la segunda (`/room/<CÓDIGO>/third`). Un invitado solo tiene la
  primera. Los invitados no hablan entre ellos: todo pasa por el anfitrión, que es quien tiene el mundo. En la misma wifi cada uno entra por su puerta (`Beacons::doors`).
- **El otro invitado.** El anfitrión le pasa a cada uno las posturas, las manos y la voz del otro tal como llegan (`Kind::kOther`), y le cuenta quién es, cómo es y si tiene el
  chat de voz (`net::Other`: `Here`, `Look`, `Voice`, `Gone`). Las versiones anteriores tiran las dos cosas, y por eso el protocolo sigue siendo el mismo.
- **El mundo.** `FriendTrades` junta los tratos de los dos: lo que cambia se les cuenta a ambos, y lo que contesta el mundo, a quien lo ha pedido. Cada uno tiene su pantalla de ordenador.
- **Las peleas.** Para los enemigos hay dos visitantes (`CombatWorld::visitorRef`), cada uno con su salud y sus menús. Los disparos, granadas y minas de uno los ve también el otro.
- **La voz** se oye entre dos cuando los dos la tienen puesta. Si llega un desconocido y el anfitrión la tenía puesta, se apaga y se le avisa.
- **La lista pública** se pide en `/public/<LISTA>/3`, que incluye las que ya tienen a uno. Las versiones anteriores no ven esas. Quien ocupa un sitio de una baliza pública
  y no viaja en 3 minutos lo pierde.
- **Al despedirse** la segunda plaza se cierra medio segundo antes que la sala: el servidor cierra las dos a la vez y se perdería el aviso.

Se prueba con `f3info red tres salas|mundo|local <Data>` y `f3info red tres pelea <Data> SuperDuperMart`: tres partidas de verdad con un servidor de mentira. Contra
`servidor/local.mjs`, `f3info red tres anfitrion <Data> ws://localhost:8787 Alice 60`, y cada invitado con `f3info red internet grabar`; también con un invitado de la 3.2.

**Sin comprobar [S]:** tres gafas de verdad, y cuánto baja el rendimiento con dos cuerpos más en pantalla.

## 21. Cuatro jugadores y la campaña entre todos (4.0)

- **La cuarta plaza** es como la tercera (`/room/<CÓDIGO>/fourth`): `f3net::kGuests`, `HelpSignal::visits_` y `rooms_`. El Vertibird tiene cuatro asientos. La lista se
  pide en `/public/<LISTA>/4`, que dice cuántos hay y para cuántos es.
- **La campaña** se elige al lanzar una baliza. No es pública: se entra con el código, o desde la lista si el anfitrión te tiene de amigo (`*campaign` en la ficha de la
  sala). Las versiones de antes no la ven (`Beacon::campaign`).
- **Los personajes** viven en la partida del anfitrión (`world/campaign.h`, sección `CAMP`). Al entrar, cada uno elige entre los que no lleva nadie, o se hace uno. Lo que
  le pasa se envía cada 3 s si ha cambiado, y al irse; si se corta, se pierde como mucho eso. En la partida propia del invitado no cambia nada.
- **La historia** la lleva la partida del anfitrión (`world/campaign.cpp`, `net/party.h`). Quien habla, activa o elige en ese momento hace de protagonista. Las respuestas salen en
  las gafas de todos y vale la primera; las tiendas se abren a quien habló. Misiones, objetivos, experiencia y notas llegan a todos. Para cruzar a otro sitio se pregunta
  al anfitrión. Las voces son las del juego: hablan a uno, no a un grupo.
- **Caer** no echa de la partida. Después de la 4.0, el caído espera 20 s: cualquiera de los otros puede levantarlo donde está tocándole con un estimulante (se gasta), y
  si no va nadie se levanta solo al lado del anfitrión. En los dos casos, con media salud. Mientras, los enemigos lo dejan, lo saben todos y sale en rojo en su brújula.
  Necesita *Chest Stimpak*. Son dos avisos nuevos (`Party::kDown`, `kRaise`), siempre a través del anfitrión; uno de la 4.0 no los entiende, y con él siguen siendo 5 s. Si cae
  el anfitrión, carga su partida como siempre. En las visitas normales el caído vuelve a la suya, como antes.
- **En la brújula** salen todos los amigos con los que se juega (también en las visitas), o la puerta que lleva a donde están.
- **Si el anfitrión carga otra partida**, los invitados se quedan y vuelven a entrar con su personaje como estaba en ella.
- **La voz** se enciende sola al entrar. Cada uno la puede quitar.
- **Saltarse el Refugio** (`world/skip_vault.cpp`): en la partida nueva. Las etapas las ponen los guiones del juego, sin vídeos ni avisos, y la partida queda como al salir
  jugándolo. Desde el resumen se puede abrir la campaña: cada uno hace su ficha a la vez, y aparece en la entrada al acabar.

Se prueba con `f3info red tres cuatro|campana|fuera <Data>` y `servidor/prueba/cuatro.mjs`.

**Sin comprobar [S]:** cuatro gafas de verdad, una historia larga entre varios, y el rendimiento con tres cuerpos más.
- **Entrar con el anfitrión en el Vertibird** (después de la 4.0): quien llega aparece ya sentado, vuele o esté posado, lo lleve el anfitrión o un invitado. Antes solo era
  así volando, y si el aparato aún no se sabía al llegar, aparecía en el aire. Se intenta durante 4 s (`FriendVisit::kBoard`). Hay cuatro asientos y como mucho cuatro
  jugadores: siempre queda uno. Se prueba con `f3info red tres entrar <Data>`.

## 22. Las cacerías de fin de semana (después de la 4.0)

`world/hunt.h` y `hunt.cpp`. De viernes a domingo, según el reloj de las gafas, al salir al Yermo llega un aviso y hay un behemoth señalado en el mapa y en la brújula.
Vale solo o con amigos; la que cuenta es la partida del anfitrión.

- **Dónde:** en los cinco sitios del juego (Evergreen Mills, Takoma Park, cerca de Jury Street, la plaza de GNR y el Capitolio); cada fin de semana empieza a mirar por uno. Si
  el behemoth de siempre está vivo y a la vista, es ese. Si ya ha muerto, llega otro al mismo sitio, lejos del jugador. Los que aún dependen de una misión no se tocan.
- **Otro behemoth** no lleva el guion del original, que cuenta los cinco para su logro.
- **Con amigos:** un supermutante más por cada invitado, si aún no han llegado. En Evergreen Mills con el de siempre, no: allí están los raiders.
- **Premio:** lo que lleve el behemoth y 250 chapas por jugador en su cuerpo. Se acaba al matarlo, o al pasar el domingo si no está cerca. Una por fin de semana.
- **Se guarda** en la sección `HUNT`. A los invitados que ya están se les cuenta con `SceneNews::kHunt`; los de la 4.0 no lo entienden y siguen jugando sin la marca.
- **En la lista de balizas públicas** sale `BEHEMOTH HUNT` donde va el sitio, mientras haya cacería. No cambia el servidor.
- **Port Dev:** `WEEKEND HUNT` (AUTO, ON, OFF) la enciende cualquier día. Cada vez que pasa a ON es otra.

Se prueba con `f3info caceria <Data>` (basta Fallout3.esm); `sitios` enseña puntos de la malla de andar para los acompañantes.

**Sin comprobar [S]:** la pelea de verdad en las gafas, con su rendimiento, y si cuatro jugadores lo encuentran fácil o difícil.
