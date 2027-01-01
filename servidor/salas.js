// Salas de F3Quest: pasa a unas gafas lo que dicen las otras, y nada más (Cloudflare Workers, plan gratuito).
//
//   wss://<servidor>/room/<CÓDIGO>     cinco letras, sin vocales (no salen palabras) y en mayúsculas
//   wss://<servidor>/room/<CÓDIGO>/third   la tercera plaza (desde la 2.8.1): otra pareja en la misma sala
//   wss://<servidor>/room/<CÓDIGO>/fourth  y la cuarta (desde la 4.0), igual
//   wss://<servidor>/public/<LISTA>    las balizas públicas: un mensaje de texto con una por línea, y se cierra
//   wss://<servidor>/public/<LISTA>/3  y también las que ya tienen a uno y aún admiten a otro (desde la 2.8.1)
//   wss://<servidor>/public/<LISTA>/4  todas en las que queda sitio, con cuántos hay, para cuántos es y si es una campaña (desde la 4.0)
//   wss://<servidor>/friends           quién de los amigos está jugando (Room.presence)
//   https://<servidor>/stats          cuánto se juega cada día, para abrirla en el navegador (Count): solo totales
//   X-F3-Role: host | guest            quien ha puesto la baliza, o quien ha escrito el código
//   X-F3-Key: 64 cifras hexadecimales  32 al azar en cada arranque (quien vuelve de un corte ocupa su propio sitio) y 32 que
//                                      siempre son las mismas en esas gafas, para poder bloquear a alguien. Port Dev añade
//                                      detrás las 64 de su clave, que se comparan con el secreto DEV_KEY
//   wss://<servidor>/dev               como guest: si se puede mandar un Live Report, en un mensaje, y se cierra. Como host, y
//                                      solo con la clave: Port Dev está jugando, y por ahí le llegan (Desk)
//
// En una sala caben dos: uno que la abre y uno que entra. Lo que envía uno (mensajes binarios) le llega al otro. El servidor
// solo dice "here <quién>" y "gone", cuando el otro llega o se va. <quién> sale de esas 32 cifras, pero no se puede volver atrás.
// Respuestas sin entrar: 404 no hay nadie con ese código; 409 el sitio está ocupado, o no se le quiere; 400 y 426, no es F3Quest.
//
// La tercera plaza: el anfitrión que la admite abre otra conexión en /third, como host y con las mismas 64 cifras, y mientras la
// tenga cabe otro invitado, que entra por /third como guest. Lo de esa pareja va igual que lo de la primera ("here", "gone" y los
// mensajes) y no se cruza con ella: lo que un invitado tenga que saber del otro se lo cuenta el anfitrión. Quien solo tiene un código
// prueba la sala, y si le dicen 409, /third: 404, no la hay (ningún anfitrión de antes de la 2.8.1 la abre); 409, ocupada, o no se le
// quiere; 403, quiere abrirla quien no es el anfitrión. En /public/<LISTA>/3 esas balizas llevan un sexto campo: third.
// Las versiones de antes no notan nada: ni ven la plaza ni cambia lo que reciben.
// La cuarta es lo mismo en /fourth: quien recibe 409 en /third la prueba. En /public/<LISTA>/4 cada línea lleva siempre nueve campos: los
// seis de /3 (el quinto y el sexto, vacíos si no hay), cuántos jugadores hay, para cuántos es y el modo ("campaign", o vacío). Las campañas
// (la línea "*campaign" de la ficha) solo las ven los amigos guardados del que la abre, y no salen en las otras dos listas: las
// versiones de antes no saben jugarlas. Los demás entran con el código.
//
// Baliza pública: el que abre envía su ficha, un mensaje binario que empieza por CARD y no se le pasa al otro. Líneas: lista
// (huella de los datos y protocolo: solo se ven los que pueden jugar juntos), nombre, nivel, sitio, 1 si no puede entrar nadie, y
// los bloqueados. Sale de la lista al quitar la baliza, y mientras tiene a alguien. "unlisted": no cabe.
//
// Port Dev: a quien está con él se le dice "here <quién> dev". Lo dice el servidor, que es quien ha visto la clave, y no el nombre.
//
// Live Report: el que abre la sala envía un mensaje que empieza por REPORT, tampoco se le pasa al otro. Líneas: lista, nombre,
// nivel, sitio, versión y dónde está (formID en hexadecimal, x, y, z). Vacío: lo retira. Desde que lo envía, en esa sala solo entra
// Port Dev. Le contestan "report <qué>": ok; busy, ya hay otro; closed, Port Dev no está; other, no tiene los mismos datos o
// protocolo; wait <min>, hace poco que envió uno; y luego, si se acaba, no (no ha podido ser) u off (Port Dev se ha ido).

import { createHash, randomUUID, timingSafeEqual } from "node:crypto";

const ROOM = /^\/room\/([BCDFGHJKLMNPQRSTVWXYZ]{5})(\/third|\/fourth)?$/;
const PUBLIC = /^\/public\/([0-9a-f]{8}-\d{1,3})(\/3|\/4)?$/;
const LIST = /^[0-9a-f]{8}-\d{1,3}$/;
const FACING = { host: "guest", guest: "host", host3: "guest3", guest3: "host3", host4: "guest4", guest4: "host4" };  // con quién habla cada uno
const GUESTS = ["guest", "guest3", "guest4"];
const MORE = { "/third": "3", "/fourth": "4" };  // las plazas de más, y cómo acaba su papel
const BIGGEST = 16384;       // bytes por mensaje
const SILENT = 15000;        // ms: un invitado habla cada segundo; callado tanto tiempo, ya no está
const CARD = 3, REPORT = 4;
const MOST_BLOCKED = 100;
const REPEAT = 4 * 60000;    // ms: la ficha que no cambia no se vuelve a apuntar antes
const BURST = 20, REFILL = 5000;  // fichas seguidas, y ms por cada una más: cada cambio es otra petición a la lista
const FORGET = 12 * 60000;   // ms sin repetirla (cada 5 minutos): se ha perdido, y fuera
const PER_HOME = 3;          // balizas públicas a la vez desde la misma conexión
const MOST = 300;            // en una lista
const SHOWN = 30;            // las que se enseñan: las últimas
const OPEN = 1;
export const DESK = {        // ms
  unanswered: 10 * 60000,    // Port Dev no va: se libera el sitio
  playerLost: 60000,         // el jugador se corta y no vuelve
  devLost: 2 * 60000,        // Port Dev se corta y no vuelve
  silent: 12 * 60000,        // el jugador lo repite cada 5 minutos: si no, se ha perdido
  again: 15 * 60000,         // entre un Live Report y el siguiente del mismo jugador
};

export default {
  async fetch(request, env, ctx) {
    const path = new URL(request.url).pathname;
    if (path === "/stats") return counter(env).fetch("https://count/stats");
    const room = path.match(ROOM);
    const list = path.match(PUBLIC);
    const desk = path === "/dev";
    const friends = path === "/friends";
    if (!room && !list && !desk && !friends) return new Response("F3Quest\n");
    if ((request.headers.get("Upgrade") || "").toLowerCase() !== "websocket") return new Response("websocket\n", { status: 426 });
    if (!/^(host|guest)$/.test(request.headers.get("X-F3-Role") || "") || !/^([0-9a-f]{64}){1,2}$/.test(request.headers.get("X-F3-Key") || ""))
      return new Response("role, key\n", { status: 400 });
    if (friends || list) tally(env, ctx, { player: whoIs(request) });
    if (friends) return env.ROOMS.get(env.ROOMS.idFromName("friends")).fetch(request);
    if (room) return env.ROOMS.get(env.ROOMS.idFromName(room[1])).fetch(request);

    if (desk && request.headers.get("X-F3-Role") === "host")
      return isDev(request, env) ? theDesk(env).fetch(request) : new Response("key\n", { status: 403 });

    const viewer = whoIs(request);
    const all = await (await (desk ? tellDesk(env, "status", { viewer }) : board(env, list[1], "list", { viewer, seats: list[2] ? Number(list[2].slice(1)) : 2 }))).text();
    const [client, server] = Object.values(new WebSocketPair());
    server.accept();
    say(server, all);
    shut(server, 1000, "bye");
    return new Response(null, { status: 101, webSocket: client });
  },
};

function board(env, list, what, body) {
  return env.BOARDS.get(env.BOARDS.idFromName(list)).fetch("https://board/" + what, { method: "POST", body: JSON.stringify(body || {}) });
}

function theDesk(env) {
  return env.DESKS.get(env.DESKS.idFromName("desk"));
}

function tellDesk(env, what, body) {
  return theDesk(env).fetch("https://desk/" + what, { method: "POST", body: JSON.stringify(body) });
}

function counter(env) {
  return env.COUNTS.get(env.COUNTS.idFromName("count"));
}

// A la cuenta del día. Nadie la espera, y si falla se juega igual
function tally(env, ctx, seen) {
  try {
    const told = counter(env).fetch("https://count/seen", { method: "POST", body: JSON.stringify(seen) }).catch(() => {});
    ctx?.waitUntil?.(told);
  } catch {}
}

function whoIs(request) {
  return hash(request.headers.get("X-F3-Key").slice(32, 64));
}

function isDev(request, env) {
  const key = request.headers.get("X-F3-Key").slice(64);
  if (!/^[0-9a-f]{64}$/.test(key) || !/^[0-9a-f]{64}$/.test(env.DEV_KEY || "")) return false;
  return timingSafeEqual(createHash("sha256").update(key).digest(), createHash("sha256").update(env.DEV_KEY).digest());
}

export class Room {
  constructor(ctx, env) {
    this.ctx = ctx;
    this.env = env;
    this.heard = new Map();  // cuándo habló cada uno. Se olvida si la sala se duerme, que es que no hablaba nadie
  }

  in(role) {
    return this.ctx.getWebSockets(role).filter((ws) => ws.readyState === OPEN);
  }

  // Las conexiones del anfitrión para las plazas de más
  extra() {
    return Object.values(MORE).flatMap((more) => this.in("host" + more));
  }

  async fetch(request) {
    if (new URL(request.url).pathname === "/told") return this.told(await request.text());  // solo la llama Desk
    const path = new URL(request.url).pathname;
    if (path === "/friends") return this.friend(request);
    const more = MORE[path.match(ROOM)[2]] || "";
    const role = request.headers.get("X-F3-Role") + more, guest = role.startsWith("guest");
    const key = request.headers.get("X-F3-Key").slice(0, 32);
    const who = whoIs(request), dev = isDev(request, this.env);
    if (more) {
      const owner = this.in("host")[0]?.deserializeAttachment();
      if (!owner || (guest && (owner.report || !this.in("host" + more).length))) return new Response("nobody\n", { status: 404 });
      if (!guest && (owner.key !== key || owner.who !== who)) return new Response("owner\n", { status: 403 });
      const twice = guest && [owner, ...GUESTS.filter((r) => r !== role).flatMap((r) => this.in(r)).map((ws) => ws.deserializeAttachment())].some((o) => o.who === who);
      if (twice || (guest && owner.not.includes(who))) return new Response("taken\n", { status: 409 });
    }
    const other = FACING[role];
    const there = this.in(role);
    const mine = there.filter((ws) => ws.deserializeAttachment().key === key);
    const taken = there.filter((ws) => !mine.includes(ws));
    const gone = guest ? taken.filter((ws) => Date.now() - (this.heard.get(ws) || 0) > SILENT) : [];
    if (taken.length > gone.length) return new Response("taken\n", { status: 409 });
    const others = this.in(other);
    const reports = role === "guest" && others.some((ws) => ws.deserializeAttachment().report);
    if (role === "guest" && (!others.length || (reports && !dev))) return new Response("nobody\n", { status: 404 });
    if (role === "guest" && others.some((ws) => ws.deserializeAttachment().not.includes(who))) return new Response("taken\n", { status: 409 });

    const [client, server] = Object.values(new WebSocketPair());
    this.ctx.acceptWebSocket(server, [role]);
    const me = { key, who, dev, not: [], room: path.match(ROOM)[1], home: home(request.headers.get("CF-Connecting-IP") || "") };
    server.serializeAttachment(me);
    this.heard.set(server, Date.now());
    for (const ws of [...mine, ...gone]) shut(ws, 4000, "replaced");
    if (role === "host") for (const ws of this.extra()) if (ws.deserializeAttachment().key !== key) shut(ws, 4000, "replaced");
    for (const ws of others) {
      const o = ws.deserializeAttachment();
      say(ws, "here " + who + (dev ? " dev" : ""));
      say(server, "here " + o.who + (o.dev ? " dev" : ""));
    }
    if (reports) await this.desk("in", { code: me.room });
    if (role !== "host") await this.list();
    const party = (this.in("host")[0]?.deserializeAttachment().mode || "") === "campaign";
    tally(this.env, this.ctx, { player: who, ...(role === "host" ? { beacon: me.room } : {}), ...(guest && !reports ? { game: me.room, visit: me.room + who, ...(party ? { campaign: me.room } : {}) } : {}) });
    return new Response(null, { status: 101, webSocket: client });
  }

  // Los amigos, en una sala solo para eso ("friends"): cada uno dice a quién tiene guardado (identificadores, uno por línea), y solo se
  // cuentan algo los que se tienen el uno al otro. Se les dice "+<quién>" al llegar, "-<quién>" al irse y "ready" tras la lista entera.
  // Aquí las etiquetas de las conexiones son los identificadores
  friend(request) {
    const who = whoIs(request);
    const [client, server] = Object.values(new WebSocketPair());
    const old = this.in(who);
    this.ctx.acceptWebSocket(server, [who]);
    server.serializeAttachment({ who, friend: true, contacts: [] });
    for (const ws of old) {
      this.farewell(ws);
      shut(ws, 4000, "replaced");
    }
    return new Response(null, { status: 101, webSocket: client });
  }

  mutual(who, contacts) {
    return contacts.flatMap((id) => this.in(id)).filter((ws) => ws.deserializeAttachment().contacts.includes(who));
  }

  farewell(ws) {
    const me = ws.deserializeAttachment();
    for (const to of this.mutual(me.who, me.contacts)) say(to, "-" + me.who);
  }

  presence(ws, message) {
    const me = ws.deserializeAttachment();
    if (typeof message === "string" || message.byteLength > 1024) return;
    const allowed = spend(me);
    if (allowed) {
      const before = me.contacts;
      me.contacts = [...new Set(new TextDecoder().decode(message).split("\n"))].filter((id) => id !== me.who && /^[0-9a-f]{16}$/.test(id)).slice(0, 50);
      for (const to of this.mutual(me.who, before.filter((id) => !me.contacts.includes(id)))) say(to, "-" + me.who);
      for (const to of this.mutual(me.who, me.contacts)) {
        if (!before.includes(to.deserializeAttachment().who)) say(to, "+" + me.who);
        say(ws, "+" + to.deserializeAttachment().who);
      }
      say(ws, "ready");
    }
    ws.serializeAttachment(me);
  }

  async webSocketMessage(ws, message) {
    if (ws.readyState === OPEN && ws.deserializeAttachment()?.friend) return this.presence(ws, message);
    if (ws.readyState !== OPEN || typeof message === "string" || message.byteLength > BIGGEST || !message.byteLength) return;
    this.heard.set(ws, Date.now());
    const role = this.ctx.getTags(ws)[0], host = role === "host";
    const first = new Uint8Array(message, 0, 1)[0];
    if (first === CARD) return host ? this.card(ws, message.slice(1)) : undefined;
    if (first === REPORT) return host ? this.report(ws, message.slice(1)) : undefined;
    for (const to of this.in(FACING[role])) say(to, message);
  }

  async desk(what, body) {
    try {
      return await (await tellDesk(this.env, what, body)).text();
    } catch {
      return "closed";
    }
  }

  async report(ws, bytes) {
    const me = ws.deserializeAttachment();
    if (me.list) return;  // una baliza pública no se vuelve privada
    if (!bytes.byteLength) {
      if (me.report) ws.serializeAttachment({ ...me, report: false }), await this.desk("drop", { code: me.room });
      return;
    }
    if (!spend(me)) return ws.serializeAttachment(me);
    const [list, name, level, place, version, space, ...at] = new TextDecoder().decode(bytes).split("\n");
    if (!LIST.test(list) || !clean(name)) return;
    const was = me.report;
    me.report = true;  // ya: mientras contesta Desk no debe entrar nadie
    ws.serializeAttachment(me);
    const card = [me.room, me.who, levelOf(level), nameOf(name), clean(place), clean(version), /^[0-9a-f]{1,8}$/.test(space) ? space : "0",
      ...[0, 1, 2].map((i) => Math.round(Number(at[i])) || 0)].join("\t");
    const word = await this.desk("ask", { code: me.room, who: me.who, home: me.home, list, card });
    if (word !== "ok") ws.serializeAttachment({ ...ws.deserializeAttachment(), report: false });
    if (word === "ok" && was) return;  // lo ha repetido
    if (word === "ok") {
      for (const guest of GUESTS.flatMap((r) => this.in(r))) if (!guest.deserializeAttachment().dev) shut(guest, 4001, "report");
    }
    say(ws, "report " + word);
  }

  // Desk ha acabado con el de esta sala
  told(word) {
    for (const ws of this.in("host")) {
      const me = ws.deserializeAttachment();
      if (!me.report) continue;
      ws.serializeAttachment({ ...me, report: false });
      say(ws, "report " + word);
    }
    return new Response();
  }

  async card(ws, bytes) {
    const [list, name, level, place, busy, ...not] = new TextDecoder().decode(bytes).split("\n");
    if (!LIST.test(list) || !clean(name)) return;
    const me = ws.deserializeAttachment();
    if (me.report || (me.list && me.list !== list) || !spend(me)) return;
    Object.assign(me, { list, name: nameOf(name), level: levelOf(level), place: clean(place), busy: busy !== "0" });
    me.mode = not.includes("*campaign") ? "campaign" : "";
    me.not = not.filter((w) => /^[0-9a-f]{16}$/.test(w)).slice(0, MOST_BLOCKED);
    me.contacts = not.filter((w) => /^\+[0-9a-f]{16}$/.test(w) && !me.not.includes(w.slice(1))).slice(0, 50).map(w => w.slice(1));
    ws.serializeAttachment(me);
    for (const guest of this.in("guest")) {
      if (!me.not.includes(guest.deserializeAttachment().who)) continue;
      shut(guest, 4001, "blocked");
      say(ws, "gone");  // ya: él puede no contestar al cierre
    }
    for (const more of Object.values(MORE))
      for (const guest of this.in("guest" + more)) {
        if (!me.not.includes(guest.deserializeAttachment().who)) continue;
        shut(guest, 4001, "blocked");
        for (const to of this.in("host" + more)) say(to, "gone");
      }
    await this.list();
  }

  // Lo que se sabe de la sala, a la lista, si ha cambiado
  async list() {
    for (const ws of this.in("host")) {
      const me = ws.deserializeAttachment();
      if (!me.list) continue;
      const card = { code: me.room, owner: me.who, contacts: me.contacts || [], name: me.name, level: me.level, place: me.place, busy: me.busy || this.in("guest").length > 0, home: me.home };
      const room = (more) => !me.busy && this.in("guest").length > 0 && this.in("host" + more).length > 0 && !this.in("guest" + more).length;
      card.third = room("3"), card.fourth = room("4");
      card.taken = 1 + GUESTS.filter((r) => this.in(r).length > 0).length, card.size = 2 + this.extra().length, card.mode = me.mode || "";
      const now = JSON.stringify(card);
      if (now === me.told && Date.now() - me.toldAt < REPEAT) continue;
      Object.assign(me, { told: now, toldAt: Date.now() });
      ws.serializeAttachment(me);
      try {
        if ((await board(this.env, me.list, "put", card)).status === 429) say(ws, "unlisted");
      } catch {}
    }
  }

  async webSocketClose(ws) {
    await this.left(ws);
  }

  async webSocketError(ws) {
    await this.left(ws);
  }

  async left(ws) {
    if (ws.deserializeAttachment()?.friend) {
      shut(ws, 1000, "bye");
      if (!this.in(this.ctx.getTags(ws)[0]).some((o) => o !== ws)) this.farewell(ws);
      return;
    }
    this.heard.delete(ws);
    const role = this.ctx.getTags(ws)[0];
    const me = ws.deserializeAttachment();
    shut(ws, 1000, "bye");
    if (this.in(role).some((o) => o !== ws)) return;  // ya ha vuelto por otra conexión
    const others = this.in(FACING[role]);
    for (const to of others) say(to, "gone");
    if (/\d$/.test(role)) return this.list();
    if (role === "host") for (const to of this.extra()) shut(to, 4000, "ended");  // sin la baliza no hay plaza
    if (role === "guest" && me?.dev && others.some((o) => o.deserializeAttachment().report)) await this.desk("out", { code: me.room });
    if (role === "host" && me?.report) await this.desk("lost", { code: me.room });
    if (role === "guest") return this.list();
    try {
      if (me?.list) await board(this.env, me.list, "drop", { code: me.room });
    } catch {}
  }
}

// La mesa de Port Dev, una sola: si está jugando, y el único Live Report que puede haber. Él entra con un WebSocket (tag "dev") y dice
// "on\n<lista>", "done\n<sala>" (ha acabado, o no puede ir), "block\n<sala>" (y que ese jugador no vuelva a enviar ninguno), "unblock"
// (a todos) y "off".
// Se le dice "report\t<sala>\t<quién>\t<nivel>\t<nombre>\t<sitio>\t<versión>\t<dónde>\t<x>\t<y>\t<z>", y "report" solo, cuando ya no lo hay.
// Las salas y la pregunta de los jugadores llegan por fetch; desde fuera no se llega
export class Desk {
  constructor(ctx, env) {
    this.ctx = ctx;
    this.env = env;
    this.sql = ctx.storage.sql;
    this.sql.exec("CREATE TABLE IF NOT EXISTS state (what TEXT PRIMARY KEY, value TEXT) WITHOUT ROWID");
    this.sql.exec("CREATE TABLE IF NOT EXISTS asked (who TEXT PRIMARY KEY, home TEXT, at INTEGER) WITHOUT ROWID");
    this.sql.exec("CREATE TABLE IF NOT EXISTS barred (who TEXT PRIMARY KEY) WITHOUT ROWID");
    if (!this.get("salt")) this.set("salt", randomUUID());
  }

  get(what) {
    const [row] = this.sql.exec("SELECT value FROM state WHERE what = ?", what).toArray();
    return row ? JSON.parse(row.value) : null;
  }

  set(what, value) {
    if (value === null) this.sql.exec("DELETE FROM state WHERE what = ?", what);
    else this.sql.exec("INSERT INTO state VALUES (?, ?) ON CONFLICT (what) DO UPDATE SET value = excluded.value", what, JSON.stringify(value));
  }

  sockets() {
    return this.ctx.getWebSockets("dev").filter((ws) => ws.readyState === OPEN);
  }

  // Lo que ha caducado, fuera; y despertarse para lo siguiente
  async tidy() {
    const now = Date.now();
    let dev = this.get("dev"), slot = this.get("slot");
    if (dev && !dev.gone && !this.sockets().length) dev.gone = now, this.set("dev", dev);  // al servidor lo han reiniciado
    if (dev?.gone && now >= dev.gone + DESK.devLost) this.set("dev", dev = null);
    const ends = slot && [slot.lost && slot.lost + DESK.playerLost, !slot.in && slot.at + DESK.unanswered, slot.seen + DESK.silent].filter(Boolean);
    if (slot && !dev) await this.free("off"), slot = null;
    else if (slot && ends.some((t) => now >= t)) await this.free("no"), slot = null;
    const next = [...(slot ? ends : []), ...(dev?.gone ? [dev.gone + DESK.devLost] : [])];
    if (next.length) await this.ctx.storage.setAlarm(Math.min(...next));
    else await this.ctx.storage.deleteAlarm();
    return { dev: this.get("dev"), slot: this.get("slot") };
  }

  alarm() {
    return this.tidy();
  }

  async free(word) {
    const slot = this.get("slot");
    if (!slot) return;
    this.set("slot", null);
    if (word === "off") this.sql.exec("DELETE FROM asked WHERE who = ?", slot.who);  // no ha sido cosa suya: puede volver a probar
    for (const ws of this.sockets()) say(ws, "report");
    if (word) try {
      await this.env.ROOMS.get(this.env.ROOMS.idFromName(slot.code)).fetch("https://room/told", { method: "POST", body: word });
    } catch {}
  }

  async fetch(request) {
    const what = new URL(request.url).pathname;
    if (what === "/dev") {
      const [client, server] = Object.values(new WebSocketPair());
      const old = this.sockets();
      this.ctx.acceptWebSocket(server, ["dev"]);
      server.serializeAttachment({ who: whoIs(request) });
      for (const ws of old) shut(ws, 4000, "replaced");
      return new Response(null, { status: 101, webSocket: client });
    }
    const b = await request.json();
    const { dev, slot } = await this.tidy();
    const mine = slot && slot.code === b.code;
    const barred = (who) => this.sql.exec("SELECT who FROM barred WHERE who = ?", who).toArray().length > 0;
    if (what === "/status") return new Response(!dev || barred(b.viewer) ? "closed" : slot ? "busy" : ["open", dev.list, dev.who].join("\t"));
    if (what === "/ask") return new Response(await this.ask(b, dev, slot, barred(b.who)));
    if (what === "/drop" && mine) await this.free("");
    if (what === "/lost" && mine) this.set("slot", { ...slot, lost: Date.now() });
    if (what === "/in" && mine) this.set("slot", { ...slot, in: true });
    if (what === "/out" && mine) this.set("slot", { ...slot, in: false, at: Date.now() });
    await this.tidy();
    return new Response();
  }

  async ask(b, dev, slot, barred) {
    const now = Date.now();
    if (!dev || barred) return "closed";
    if (slot && slot.code === b.code && slot.who === b.who) {
      this.set("slot", { ...slot, seen: now, lost: 0 });
      await this.tidy();
      return "ok";
    }
    if (slot) return "busy";
    if (dev.list !== b.list) return "other";
    const home = hash(this.get("salt") + b.home);
    this.sql.exec("DELETE FROM asked WHERE at < ?", now - DESK.again);
    const [{ last }] = this.sql.exec("SELECT MAX(at) AS last FROM asked WHERE who = ? OR home = ?", b.who, home).toArray();
    if (last) return "wait " + Math.ceil((last + DESK.again - now) / 60000);
    this.sql.exec("INSERT INTO asked VALUES (?, ?, ?)", b.who, home, now);
    this.set("slot", { code: b.code, who: b.who, card: b.card, at: now, seen: now, lost: 0, in: false });
    for (const ws of this.sockets()) say(ws, "report\t" + b.card);
    await this.tidy();
    return "ok";
  }

  async webSocketMessage(ws, message) {
    if (ws.readyState !== OPEN) return;
    const [word, about] = (typeof message === "string" ? message : new TextDecoder().decode(message)).split("\n");
    const slot = this.get("slot"), that = slot && slot.code === about;
    if (word === "on" && LIST.test(about)) {
      this.set("dev", { list: about, who: ws.deserializeAttachment().who, gone: 0 });
      say(ws, slot ? "report\t" + slot.card : "report");
    }
    if (word === "off") this.set("dev", null);
    if (word === "block" && that) this.sql.exec("INSERT INTO barred VALUES (?) ON CONFLICT DO NOTHING", slot.who);
    if (word === "unblock") this.sql.exec("DELETE FROM barred");
    if (that && (word === "done" || word === "block")) await this.free("no");
    await this.tidy();
  }

  async webSocketClose(ws) {
    shut(ws, 1000, "bye");
    if (this.sockets().some((o) => o !== ws)) return;
    const dev = this.get("dev");
    if (dev && !dev.gone) this.set("dev", { ...dev, gone: Date.now() });
    await this.tidy();
  }

  async webSocketError(ws) {
    await this.webSocketClose(ws);
  }
}

// Una lista de balizas públicas. Solo la llaman las salas y la petición de verla, de arriba; desde fuera no se llega
export class Board {
  constructor(ctx) {
    this.sql = ctx.storage.sql;
    this.sql.exec("CREATE TABLE IF NOT EXISTS beacons (code TEXT PRIMARY KEY, name TEXT, level INTEGER, place TEXT, busy INTEGER, home TEXT, since INTEGER, seen INTEGER) WITHOUT ROWID");
    this.sql.exec("CREATE TABLE IF NOT EXISTS audience (code TEXT PRIMARY KEY, owner TEXT, contacts TEXT) WITHOUT ROWID");
    this.sql.exec("CREATE TABLE IF NOT EXISTS seats (code TEXT PRIMARY KEY, taken INTEGER, size INTEGER, mode TEXT) WITHOUT ROWID");
    this.sql.exec("CREATE TABLE IF NOT EXISTS salt (salt TEXT)");
    if (!this.sql.exec("SELECT salt FROM salt").toArray().length) this.sql.exec("INSERT INTO salt VALUES (?)", randomUUID());
    this.salt = this.sql.exec("SELECT salt FROM salt").toArray()[0].salt;
  }

  async fetch(request) {
    const what = new URL(request.url).pathname;
    const b = await request.json();
    const now = Date.now();
    if (what === "/drop" || what === "/put") for (const table of ["audience", "seats"]) this.sql.exec("DELETE FROM " + table + " WHERE code = ?", b.code);
    if (what === "/drop") {
      this.sql.exec("DELETE FROM beacons WHERE code = ?", b.code);
      return new Response();
    }
    if (what === "/put") {
      this.sql.exec("DELETE FROM beacons WHERE seen < ?", now - FORGET);
      for (const table of ["audience", "seats"]) this.sql.exec("DELETE FROM " + table + " WHERE code NOT IN (SELECT code FROM beacons)");
      // De la conexión solo se apunta un resumen que no se puede deshacer, y se borra con la baliza
      const from = hash(this.salt + b.home);
      const [{ total, same }] = this.sql.exec("SELECT COUNT(*) AS total, COALESCE(SUM(home = ?), 0) AS same FROM beacons WHERE code != ?", from, b.code).toArray();
      if (total >= MOST || same >= PER_HOME) {
        this.sql.exec("DELETE FROM beacons WHERE code = ?", b.code);
        return new Response("full\n", { status: 429 });
      }
      this.sql.exec("INSERT INTO beacons VALUES (?, ?, ?, ?, ?, ?, ?, ?) ON CONFLICT (code) DO UPDATE SET name = excluded.name, level = excluded.level, place = excluded.place, busy = excluded.busy, home = excluded.home, seen = excluded.seen",
        b.code, b.name, b.level, b.place, b.third ? 2 : b.fourth ? 3 : b.busy ? 1 : 0, from, now, now);
      this.sql.exec("INSERT INTO seats VALUES (?, ?, ?, ?)", b.code, b.taken || 1, b.size || 2, b.mode || "");
      if (b.contacts?.length) this.sql.exec("INSERT INTO audience VALUES (?, ?, ?)", b.code, b.owner, "|" + b.contacts.join("|") + "|");
      return new Response();
    }
    const all = this.sql.exec("SELECT code, level, name, place, busy, taken, size, mode, CASE WHEN instr(contacts, ?) > 0 THEN owner END AS contact FROM beacons LEFT JOIN audience USING(code) LEFT JOIN seats USING(code) WHERE (busy = 0 OR (busy > 1 AND busy < ?)) AND (COALESCE(mode, '') = '' OR (? AND contact IS NOT NULL)) AND seen >= ? ORDER BY (contact IS NOT NULL) DESC, since DESC LIMIT ?", "|" + b.viewer + "|", b.seats || 2, b.seats === 4 ? 1 : 0, now - FORGET, SHOWN).toArray();
    if (b.seats === 4) return new Response(all.map((r) => [r.code, r.level, r.name, r.place, r.contact || "", r.busy > 1 ? "third" : "", r.taken || 1, r.size || 2, r.mode || ""].join("\t")).join("\n"));
    return new Response(all.map((r) => [r.code, r.level, r.name, r.place].join("\t") + (r.busy === 2 ? "\t" + (r.contact || "") + "\tthird" : r.contact ? "\t" + r.contact : "")).join("\n"));
  }
}

// Cuánto se juega cada día (UTC), una sola. De cada día quedan cinco números: jugadores distintos, balizas puestas, partidas en las que
// entró alguien, cuántas eran campañas, y cuántos entraron. Para no contar dos veces a quien vuelve de un corte se apunta un resumen suyo
// hecho con una sal de ese día; al empezar el siguiente se borran los resúmenes y la sal, y ya no hay con qué saber quién era nadie
const COUNTED = { player: "players", beacon: "beacons", game: "games", campaign: "campaigns", visit: "visits" };
const MOST_SEEN = 20000;     // en un día: a partir de ahí no se cuenta más
const DAYS = 30;             // los que se enseñan
export class Count {
  constructor(ctx) {
    this.sql = ctx.storage.sql;
    this.sql.exec("CREATE TABLE IF NOT EXISTS days (day TEXT PRIMARY KEY, players INTEGER, beacons INTEGER, games INTEGER, campaigns INTEGER, visits INTEGER) WITHOUT ROWID");
    this.sql.exec("CREATE TABLE IF NOT EXISTS seen (id TEXT PRIMARY KEY) WITHOUT ROWID");
    this.sql.exec("CREATE TABLE IF NOT EXISTS salt (day TEXT, salt TEXT)");
  }

  today() {
    return new Date().toISOString().slice(0, 10);
  }

  // La sal de hoy. La de otro día, y lo apuntado con ella, fuera
  salt(day) {
    const [row] = this.sql.exec("SELECT day, salt FROM salt").toArray();
    if (row?.day === day) return row.salt;
    const salt = randomUUID();
    this.sql.exec("DELETE FROM seen");
    this.sql.exec("DELETE FROM salt");
    this.sql.exec("INSERT INTO salt VALUES (?, ?)", day, salt);
    return salt;
  }

  async fetch(request) {
    const b = new URL(request.url || request).pathname === "/seen" ? await request.json() : null;
    const day = this.today(), salt = this.salt(day);
    if (!b) return new Response(page(this.sql.exec("SELECT * FROM days ORDER BY day DESC LIMIT ?", DAYS).toArray(), day), { headers: {
      "Content-Type": "text/html; charset=utf-8", "Cache-Control": "max-age=60", "Content-Security-Policy": "default-src 'none'; style-src 'unsafe-inline'" } });
    let [{ total }] = this.sql.exec("SELECT COUNT(*) AS total FROM seen").toArray();
    for (const what in COUNTED) {
      if (!b[what] || total >= MOST_SEEN) continue;
      const id = hash(salt + what + b[what]);
      if (this.sql.exec("SELECT id FROM seen WHERE id = ?", id).toArray().length) continue;
      this.sql.exec("INSERT INTO seen VALUES (?)", id), ++total;
      this.sql.exec("INSERT INTO days VALUES (?, 0, 0, 0, 0, 0) ON CONFLICT (day) DO NOTHING", day);
      this.sql.exec("UPDATE days SET " + COUNTED[what] + " = " + COUNTED[what] + " + 1 WHERE day = ?", day);
    }
    return new Response();
  }
}

// La página: un día por fila, con una barra para los jugadores
function page(days, today) {
  const names = { players: "Jugadores", beacons: "Salas abiertas", games: "Partidas con amigos", campaigns: "Campañas", visits: "Visitas" };
  const most = Math.max(1, ...days.map((d) => d.players));
  const rows = days.map((d) => `<tr><th>${d.day}${d.day === today ? " (hoy)" : ""}</th>` + Object.keys(names).map((k) => `<td>${d[k]}</td>`).join("") + `<td><i style="width:${Math.round(d.players / most * 160)}px"></i></td></tr>`).join("\n");
  return `<!DOCTYPE html><html lang="es"><meta charset="utf-8"><meta name="viewport" content="width=device-width"><meta name="robots" content="noindex"><title>F3Quest: conexiones por día</title>
<style>body{background:#0b120b;color:#a6e6a0;font:16px system-ui,sans-serif;margin:2em}h1{font-size:1.3em}table{border-collapse:collapse}th,td{padding:.35em .9em;text-align:right;border-bottom:1px solid #243824;font-weight:400;font-variant-numeric:tabular-nums}i{display:block;height:.8em;background:#6fbf68}p{color:#8fb58b;max-width:46em}</style>
<h1>F3Quest: conexiones por día</h1>
<table><tr><th>Día</th>${Object.values(names).map((n) => `<th>${n}</th>`).join("")}<th></th></tr>
${rows}</table>
${days.length ? "" : "<p>Todavía no hay nada que contar.</p>"}
<p>Los días van en hora UTC. Jugadores: gafas distintas que han usado el modo online. Visitas: cuántos amigos han entrado en la partida de otro. Las partidas en la misma wifi no pasan por aquí. Solo se guardan estos totales, no quién es nadie.</p></html>`;
}

function clean(text) {
  return (text || "").replace(/[\p{C}\p{Zl}\p{Zp}<>]/gu, "").trim().slice(0, 40);
}

// Nadie se llama como Port Dev: la insignia la da la clave
function nameOf(text) {
  const name = clean(text);
  const plain = name.normalize("NFKD").toLowerCase().replace(/0/g, "o").replace(/3/g, "e").replace(/[^a-z]/g, "");
  return plain.includes("portdev") ? "Player" : name;
}

function levelOf(text) {
  return Math.min(99, Math.max(1, parseInt(text) || 1));
}

// Fichas y avisos seguidos: cada uno es otra petición
function spend(me) {
  const now = Date.now(), left = Math.min(BURST, (me.left ?? BURST) + (now - (me.cardAt || now)) / REFILL);
  if (left < 1) return false;
  me.left = left - 1, me.cardAt = now;
  return true;
}

function hash(text) {
  return createHash("sha256").update(text).digest("hex").slice(0, 16);
}

// La conexión de una casa: en IPv6 cambia el final de la dirección, pero no el principio
function home(ip) {
  return ip.includes(":") ? ip.split(":").slice(0, 4).join(":") : ip;
}

function say(ws, what) {
  try {
    ws.send(what);
  } catch {}
}

function shut(ws, code, why) {
  try {
    ws.close(code, why);
  } catch {}
}
