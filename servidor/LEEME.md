# Servidor de salas

Para que dos gafas en casas distintas jueguen juntas. Pasa a cada una lo que dice la otra, y tiene la lista de balizas públicas. Va en el
plan gratuito de Cloudflare y no necesita mantenimiento.

| Fichero | Qué es |
|---|---|
| `salas.js`, `wrangler.jsonc` | El servidor y su configuración |
| `direccion.txt` | Su dirección, que va en el APK. **Vacío: el APK sale sin partidas por internet** |
| `local.mjs` | El mismo servidor en este PC, para probar sin cuenta. No instala nada |
| `prueba/Prueba.java` | Prueba de la conexión de las gafas en el PC |
| `prueba/publicas.mjs` | Prueba de las balizas públicas y de los abusos |
| `prueba/tres.mjs` | Prueba de la tercera plaza, de los amigos y de que las versiones de antes no notan nada |
| `prueba/cuenta.mjs` | Prueba de la cuenta de conexiones de cada día |
| `prueba/cuatro.mjs` | Prueba de la cuarta plaza y de las campañas, que solo ven los amigos guardados |

## Ponerlo en marcha (una vez)

1. Crear una cuenta gratuita en <https://dash.cloudflare.com/sign-up>.
2. En esta carpeta, entrar en la cuenta. Abre el navegador para dar permiso, y la primera vez descarga la herramienta de
   Cloudflare (`wrangler`), que se queda en el PC y no va en el repositorio ni en el APK:

   ```powershell
   npx wrangler login
   ```
3. Subirlo. La primera vez pide un nombre para la dirección. **Va dentro del APK y lo puede ver cualquiera: mejor que no sea un
   nombre real.**

   ```powershell
   npx wrangler deploy
   ```
4. Al acabar enseña una dirección `https://f3quest.<nombre>.workers.dev`. Abierta en el navegador dice `F3Quest`.
5. Escribirla en `direccion.txt` empezando por `wss://` en vez de `https://`, y hacer el APK con `python tools/build_apk.py`.

Si cambia `salas.js` o `wrangler.jsonc`, se repite solo el paso 3. La dirección es la misma.

## Límites del plan gratuito

Son 100.000 peticiones al día para todos los que jueguen, y 20 mensajes cuentan como una. Una pareja envía unos 40 mensajes por
segundo **si pasa por el servidor**, así que salen **unas 13 horas de pareja al día**. La página de precios no aclara si lo de contar 20 como una vale también
en el plan gratuito: si no valiera, serían unos 40 minutos. Se ve en el panel de Cloudflare después de jugar un rato. Al
agotarse deja de funcionar hasta las 00:00 UTC, sin cobrar nada; en la misma wifi se sigue jugando. Una baliza puesta sin nadie no gasta.

Cuando los routers dejan que las gafas se hablen directamente, que es lo que se intenta siempre, una pareja gasta solo unas pocas
peticiones para encontrarse, y ese tiempo no cuenta.

## Tres jugadores

El servidor lo admite desde la 2.8.1 y el juego desde la 3.3. El anfitrión abre una segunda conexión en `/room/<CÓDIGO>/third` y por ahí entra
el tercero: son dos parejas en la misma sala, y el anfitrión le cuenta a cada invitado lo que tiene que saber del otro. Mientras nadie la
abra, la sala es de dos, como hasta ahora, y las versiones anteriores ni la ven ni reciben nada distinto. Está todo explicado al principio
de `salas.js`. Tres jugadores que pasen por el servidor gastan el doble que dos.

## Quién ve qué

La conexión va cifrada entre cada gafa y Cloudflare, no de una gafa a otra: el servidor podría leer lo que pasa por él (la partida del
anfitrión, posturas, objetos, el nombre del personaje y, si los dos encienden el chat de voz, lo que hablan). No lo guarda. Cloudflare ve la IP de cada uno; el amigo también, si
van directos. Lo directo va cifrado de una gafa a la otra, con claves que se dan por el servidor. Quien tenga el código
puede entrar mientras la baliza esté puesta. Son unos cuatro millones de códigos, y cambia cada vez que se pone.

**Conexiones por día.** En `https://<servidor>/stats`, desde cualquier navegador: jugadores distintos, salas abiertas, partidas, campañas y visitas de los últimos 30 días
(`Count`). La puede abrir cualquiera que sepa la dirección, y solo tiene totales. Para no contar dos veces al mismo se apunta un resumen hecho con una sal de ese día; los
resúmenes y la sal se borran con la primera conexión, o visita a la página, del día siguiente. Cada conexión gasta una petición más. Las partidas en la misma wifi no pasan por el servidor y no cuentan.

**Balizas públicas.** Mientras está puesta, el servidor guarda su código, el nombre del personaje, el nivel, el sitio y un resumen de la conexión que no se
puede deshacer (para que nadie llene la lista). Se borra al quitarla, o a los 12 minutos si se pierde. El nombre, el nivel y el sitio los ve cualquiera.
Cada baliza pública gasta unas pocas peticiones por hora, y mirar la lista, dos.

**Port Dev y Live Report.** El autor del port tiene una clave en sus gafas (`tools/clave_port_dev.py`) y el servidor, la misma en el secreto `DEV_KEY`. Con
ella el servidor le dice al otro jugador que es él, reserva el nombre «Port Dev» y sabe cuándo está jugando. Todo eso, solo mientras tenga encendido `DEV MODE` en la pausa: al arrancar está apagado y la clave no se envía. Un jugador puede entonces enviarle un Live Report: su
nombre, nivel, sitio y versión, que solo ve él, y solo él puede entrar en esa sala. Hay uno a la vez y se borra al acabar. Del jugador se guarda 15 minutos un
resumen, para que no envíe otro, y el de los que se bloquean, hasta desbloquearlos. Preguntar si está gasta dos peticiones, como mucho cada 5 minutos.

Se pone una vez, antes de dejar la clave en las gafas, y se pega cuando la pide (nunca en un fichero del repositorio). Subirlo corta un momento las partidas:

```powershell
npx wrangler secret put DEV_KEY
npx wrangler deploy
```

Si la clave se pierde o la ve alguien, se hace otra y se cambian las dos.

## Probar en este PC

```powershell
node servidor/local.mjs 8787 40
```

El `40` son los milisegundos que tarda cada mensaje. Con eso en marcha: `f3info red internet servidor <Data> ws://localhost:8787` (y `directo` al final para que no pase por él).
Para probar las gafas contra este PC, en la misma wifi: `python tools/build_apk.py --salas ws://<dirección del PC>:8787`.

Las balizas públicas, contra ese servidor o contra el motor de Cloudflare en este PC, sin cuenta (`npx wrangler dev --local --port 8787`):

```powershell
node servidor/prueba/publicas.mjs ws://localhost:8787
```
```powershell
node servidor/prueba/tres.mjs ws://localhost:8787
```
```powershell
node servidor/prueba/cuatro.mjs ws://localhost:8787
```
```powershell
node servidor/prueba/cuenta.mjs ws://localhost:8787
```

Port Dev y los Live Report, con una clave cualquiera de 64 cifras hexadecimales y los plazos 600 veces más cortos:

```powershell
$env:DEV_KEY = "<64 cifras>"; $env:F3_FAST = "600"; node servidor/local.mjs 8788
```
```powershell
$env:DEV_KEY = "<las mismas>"; node servidor/prueba/portdev.mjs ws://localhost:8788
```

La conexión de las gafas (con `tls` mira también que rechace certificados malos, en badssl.com):

```powershell
javac --release 11 -encoding UTF-8 -d build-pc/java android/java/io/f3quest/RelaySocket.java servidor/prueba/Prueba.java
```
```powershell
java -cp build-pc/java Prueba ws://localhost:8787 tls
```
