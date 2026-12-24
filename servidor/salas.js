// Salas de F3Quest: pasa a unas gafas lo que dicen las otras, y nada más (Cloudflare Workers, plan gratuito).
//
//   wss://<servidor>/room/<CÓDIGO>     cinco letras, sin vocales (no salen palabras) y en mayúsculas
//   wss://<servidor>/public/<LISTA>    las balizas públicas: un mensaje de texto con una por línea, y se cierra
//   X-F3-Role: host | guest            quien ha puesto la baliza, o quien ha escrito el código
//   X-F3-Key: 64 cifras hexadecimales  32 al azar en cada arranque (quien vuelve de un corte ocupa su propio sitio) y 32 que
//                                      siempre son las mismas en esas gafas, para poder bloquear a alguien
//
// En una sala caben dos: uno que la abre y uno que entra. Lo que envía uno (mensajes binarios) le llega al otro. El servidor
// solo dice "here <quién>" y "gone", cuando el otro llega o se va. <quién> sale de esas 32 cifras, pero no se puede volver atrás.
// Respuestas sin entrar: 404 no hay nadie con ese código; 409 el sitio está ocupado, o no se le quiere; 400 y 426, no es F3Quest.
//
// Baliza pública: el que abre envía su ficha, un mensaje binario que empieza por CARD y no se le pasa al otro. Líneas: lista
// (huella de los datos y protocolo: solo se ven los que pueden jugar juntos), nombre, nivel, sitio, 1 si no puede entrar nadie, y
// los bloqueados. Sale de la lista al quitar la baliza, y mientras tiene a alguien. "unlisted": no cabe.

import { createHash, randomUUID } from "node:crypto";

const ROOM = /^\/room\/([BCDFGHJKLMNPQRSTVWXYZ]{5})$/;
const PUBLIC = /^\/public\/([0-9a-f]{8}-\d{1,3})$/;
const BIGGEST = 16384;       // bytes por mensaje
const SILENT = 15000;        // ms: un invitado habla cada segundo; callado tanto tiempo, ya no está
const CARD = 3;
const MOST_BLOCKED = 100;
const REPEAT = 4 * 60000;    // ms: la ficha que no cambia no se vuelve a apuntar antes
const BURST = 20, REFILL = 5000;  // fichas seguidas, y ms por cada una más: cada cambio es otra petición a la lista
const FORGET = 12 * 60000;   // ms sin repetirla (cada 5 minutos): se ha perdido, y fuera
const PER_HOME = 3;          // balizas públicas a la vez desde la misma conexión
const MOST = 300;            // en una lista
const SHOWN = 30;            // las que se enseñan: las últimas
const OPEN = 1;

export default {
  async fetch(request, env) {
    const path = new URL(request.url).pathname;
    const room = path.match(ROOM);
    const list = path.match(PUBLIC);
    if (!room && !list) return new Response("F3Quest\n");
    if ((request.headers.get("Upgrade") || "").toLowerCase() !== "websocket") return new Response("websocket\n", { status: 426 });
    if (!/^(host|guest)$/.test(request.headers.get("X-F3-Role") || "") || !/^[0-9a-f]{64}$/.test(request.headers.get("X-F3-Key") || ""))
      return new Response("role, key\n", { status: 400 });
    if (room) return env.ROOMS.get(env.ROOMS.idFromName(room[1])).fetch(request);

    const all = await (await board(env, list[1], "list", { viewer: hash(request.headers.get("X-F3-Key").slice(32)) })).text();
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

export class Room {
  constructor(ctx, env) {
    this.ctx = ctx;
    this.env = env;
    this.heard = new Map();  // cuándo habló cada uno. Se olvida si la sala se duerme, que es que no hablaba nadie
  }

  in(role) {
    return this.ctx.getWebSockets(role).filter((ws) => ws.readyState === OPEN);
  }

  async fetch(request) {
    const role = request.headers.get("X-F3-Role");
    const key = request.headers.get("X-F3-Key").slice(0, 32);
    const who = hash(request.headers.get("X-F3-Key").slice(32));
    const other = role === "host" ? "guest" : "host";
    const there = this.in(role);
    const mine = there.filter((ws) => ws.deserializeAttachment().key === key);
    const taken = there.filter((ws) => !mine.includes(ws));
    const gone = role === "guest" ? taken.filter((ws) => Date.now() - (this.heard.get(ws) || 0) > SILENT) : [];
    if (taken.length > gone.length) return new Response("taken\n", { status: 409 });
    const others = this.in(other);
    if (role === "guest" && !others.length) return new Response("nobody\n", { status: 404 });
    if (role === "guest" && others.some((ws) => ws.deserializeAttachment().not.includes(who))) return new Response("taken\n", { status: 409 });

    const [client, server] = Object.values(new WebSocketPair());
    this.ctx.acceptWebSocket(server, [role]);
    const me = { key, who, not: [], room: new URL(request.url).pathname.match(ROOM)[1], home: home(request.headers.get("CF-Connecting-IP") || "") };
    server.serializeAttachment(me);
    this.heard.set(server, Date.now());
    for (const ws of [...mine, ...gone]) shut(ws, 4000, "replaced");
    for (const ws of others) {
      say(ws, "here " + who);
      say(server, "here " + ws.deserializeAttachment().who);
    }
    if (role === "guest") await this.list();
    return new Response(null, { status: 101, webSocket: client });
  }

  async webSocketMessage(ws, message) {
    if (ws.readyState !== OPEN || typeof message === "string" || message.byteLength > BIGGEST || !message.byteLength) return;
    this.heard.set(ws, Date.now());
    const host = this.ctx.getTags(ws)[0] === "host";
    if (new Uint8Array(message, 0, 1)[0] === CARD) return host ? this.card(ws, message.slice(1)) : undefined;
    for (const to of this.in(host ? "guest" : "host")) say(to, message);
  }

  async card(ws, bytes) {
    const [list, name, level, place, busy, ...not] = new TextDecoder().decode(bytes).split("\n");
    if (!PUBLIC.test("/public/" + list) || !clean(name)) return;
    const me = ws.deserializeAttachment();
    if (me.list && me.list !== list) return;
    const now = Date.now(), left = Math.min(BURST, (me.left ?? BURST) + (now - (me.cardAt || now)) / REFILL);
    if (left < 1) return;
    me.left = left - 1, me.cardAt = now;
    Object.assign(me, { list, name: clean(name), level: Math.min(99, Math.max(1, parseInt(level) || 1)), place: clean(place), busy: busy !== "0" });
    me.not = not.filter((w) => /^[0-9a-f]{16}$/.test(w)).slice(0, MOST_BLOCKED);
    me.contacts = not.filter((w) => /^\+[0-9a-f]{16}$/.test(w) && !me.not.includes(w.slice(1))).slice(0, 50).map(w => w.slice(1));
    ws.serializeAttachment(me);
    for (const guest of this.in("guest")) {
      if (!me.not.includes(guest.deserializeAttachment().who)) continue;
      shut(guest, 4001, "blocked");
      say(ws, "gone");  // ya: él puede no contestar al cierre
    }
    await this.list();
  }

  // Lo que se sabe de la sala, a la lista, si ha cambiado
  async list() {
    for (const ws of this.in("host")) {
      const me = ws.deserializeAttachment();
      if (!me.list) continue;
      const card = { code: me.room, owner: me.who, contacts: me.contacts || [], name: me.name, level: me.level, place: me.place, busy: me.busy || this.in("guest").length > 0, home: me.home };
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
    this.heard.delete(ws);
    const role = this.ctx.getTags(ws)[0];
    const me = ws.deserializeAttachment();
    shut(ws, 1000, "bye");
    if (this.in(role).some((o) => o !== ws)) return;  // ya ha vuelto por otra conexión
    for (const to of this.in(role === "host" ? "guest" : "host")) say(to, "gone");
    if (role === "guest") return this.list();
    try {
      if (me?.list) await board(this.env, me.list, "drop", { code: me.room });
    } catch {}
  }
}

// Una lista de balizas públicas. Solo la llaman las salas y la petición de verla, de arriba; desde fuera no se llega
export class Board {
  constructor(ctx) {
    this.sql = ctx.storage.sql;
    this.sql.exec("CREATE TABLE IF NOT EXISTS beacons (code TEXT PRIMARY KEY, name TEXT, level INTEGER, place TEXT, busy INTEGER, home TEXT, since INTEGER, seen INTEGER) WITHOUT ROWID");
    this.sql.exec("CREATE TABLE IF NOT EXISTS audience (code TEXT PRIMARY KEY, owner TEXT, contacts TEXT) WITHOUT ROWID");
    this.sql.exec("CREATE TABLE IF NOT EXISTS salt (salt TEXT)");
    if (!this.sql.exec("SELECT salt FROM salt").toArray().length) this.sql.exec("INSERT INTO salt VALUES (?)", randomUUID());
    this.salt = this.sql.exec("SELECT salt FROM salt").toArray()[0].salt;
  }

  async fetch(request) {
    const what = new URL(request.url).pathname;
    const b = await request.json();
    const now = Date.now();
    if (what === "/drop" || what === "/put") this.sql.exec("DELETE FROM audience WHERE code = ?", b.code);
    if (what === "/drop") {
      this.sql.exec("DELETE FROM beacons WHERE code = ?", b.code);
      return new Response();
    }
    if (what === "/put") {
      this.sql.exec("DELETE FROM beacons WHERE seen < ?", now - FORGET);
      this.sql.exec("DELETE FROM audience WHERE code NOT IN (SELECT code FROM beacons)");
      // De la conexión solo se apunta un resumen que no se puede deshacer, y se borra con la baliza
      const from = hash(this.salt + b.home);
      const [{ total, same }] = this.sql.exec("SELECT COUNT(*) AS total, COALESCE(SUM(home = ?), 0) AS same FROM beacons WHERE code != ?", from, b.code).toArray();
      if (total >= MOST || same >= PER_HOME) {
        this.sql.exec("DELETE FROM beacons WHERE code = ?", b.code);
        return new Response("full\n", { status: 429 });
      }
      this.sql.exec("INSERT INTO beacons VALUES (?, ?, ?, ?, ?, ?, ?, ?) ON CONFLICT (code) DO UPDATE SET name = excluded.name, level = excluded.level, place = excluded.place, busy = excluded.busy, home = excluded.home, seen = excluded.seen",
        b.code, b.name, b.level, b.place, b.busy ? 1 : 0, from, now, now);
      if (b.contacts?.length) this.sql.exec("INSERT INTO audience VALUES (?, ?, ?)", b.code, b.owner, "|" + b.contacts.join("|") + "|");
      return new Response();
    }
    const all = this.sql.exec("SELECT code, level, name, place, CASE WHEN instr(contacts, ?) > 0 THEN owner END AS contact FROM beacons LEFT JOIN audience USING(code) WHERE busy = 0 AND seen >= ? ORDER BY (contact IS NOT NULL) DESC, since DESC LIMIT ?", "|" + b.viewer + "|", now - FORGET, SHOWN).toArray();
    return new Response(all.map((r) => [r.code, r.level, r.name, r.place].join("\t") + (r.contact ? "\t" + r.contact : "")).join("\n"));
  }
}

function clean(text) {
  return (text || "").replace(/[\p{C}\p{Zl}\p{Zp}<>]/gu, "").trim().slice(0, 40);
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
