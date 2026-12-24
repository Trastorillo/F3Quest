// Las balizas públicas y los abusos, contra las salas en marcha: node servidor/prueba/publicas.mjs ws://localhost:8787
import http from "node:http";
import crypto from "node:crypto";

const server = process.argv[2] || "ws://localhost:8787";
const nap = (ms) => new Promise((r) => setTimeout(r, ms));
let bad = 0;
const check = (ok, what) => { console.log((ok ? "  bien  " : "  MAL   ") + what); if (!ok) ++bad; };
const hex = () => crypto.randomBytes(16).toString("hex");
const code = () => Array.from({ length: 5 }, () => "BCDFGHJKLMNPQRSTVWXYZ"[crypto.randomInt(21)]).join("");
const list = "0000" + crypto.randomBytes(2).toString("hex") + "-5";  // una nueva cada vez

// Un cliente mínimo: con las cabeceras del juego, que el WebSocket de Node no deja poner
class Client {
  constructor(path, role, key = hex() + hex(), ip = "") {
    this.got = [], this.code = 0, this.open = false;
    this.ready = new Promise((done) => {
      const u = new URL(server.replace("ws", "http") + path);
      const r = http.request({ host: u.hostname, port: u.port, path: u.pathname, headers: { Connection: "Upgrade", Upgrade: "websocket", "Sec-WebSocket-Version": 13,
        "Sec-WebSocket-Key": crypto.randomBytes(16).toString("base64"), "X-F3-Role": role, "X-F3-Key": key, ...(ip ? { "CF-Connecting-IP": ip } : {}) } });
      r.on("response", (a) => { this.code = a.statusCode; a.resume(); done(this); });
      r.on("error", () => done(this));
      r.on("upgrade", (a, s, early) => {
        this.s = s, this.open = true, this.code = 101;
        let buf = early;
        const read = (more) => {
          buf = Buffer.concat([buf, more]);
          while (buf.length >= 2) {
            let n = buf[1] & 127, at = 2;
            if (n === 126) { if (buf.length < 4) return; n = buf.readUInt16BE(2), at = 4; }
            if (buf.length < at + n) return;
            const op = buf[0] & 15, d = Buffer.from(buf.subarray(at, at + n));
            buf = buf.subarray(at + n);
            if (op === 1) this.got.push(d.toString());
            if (op === 2) this.got.push(d);
            if (op === 8) this.open = false;
          }
        };
        s.on("data", read).on("close", () => { this.open = false; }).on("error", () => {});
        read(Buffer.alloc(0));
        done(this);
      });
      r.end();
    });
  }
  send(d) {
    d = Buffer.from(d);
    const h = d.length < 126 ? Buffer.from([0x82, 0x80 | d.length, 0, 0, 0, 0]) : Buffer.from([0x82, 0x80 | 126, d.length >> 8, d.length & 255, 0, 0, 0, 0]);
    this.s.write(Buffer.concat([h, d]));
  }
  card(name, { level = 3, place = "Megaton", busy = 0, not = [], to = list } = {}) {
    this.send(Buffer.concat([Buffer.from([3]), Buffer.from([to, name, level, place, busy, ...not].join("\n"))]));
    return nap(150);
  }
  close() { this.s?.destroy(); return nap(150); }
}
const all = async (which = list, key) => {
  const c = await new Client("/public/" + which, "guest", key).ready;
  await nap(150);
  return { c, rows: (c.got[0] || "").split("\n").filter(Boolean).map((l) => l.split("\t")) };
};
const host = async (name, o = {}, ip) => {
  const room = code(), h = await new Client("/room/" + room, "host", undefined, ip).ready;
  h.room = room;
  if (name) await h.card(name, o);
  return h;
};

let l = await all();
check(l.c.code === 101 && l.c.got.length === 1 && !l.rows.length && !l.c.open, "lista vacía: un mensaje y se cierra");
const a = await host("Alice", { level: 7 }, "10.0.0.1");
l = await all();
check(l.rows.length === 1 && l.rows[0].join() === [a.room, 7, "Alice", "Megaton"].join(), "Alice sale con su código, nivel y sitio");
const secret = await host("", {}, "10.0.0.2");
check((await all()).rows.length === 1, "quien no la hace pública no sale");
check(!(await all("00000001-5")).rows.length, "con otros datos del juego, otra lista");
await a.card("Alice", { level: 8, place: "Vault 101" });
l = await all();
check(l.rows.length === 1 && l.rows[0][1] === "8" && l.rows[0][3] === "Vault 101", "si se mueve, cambia");
const kb = hex() + hex(), b = await new Client("/room/" + a.room, "guest", kb).ready;
await nap(150);
check(b.code === 101 && !(await all()).rows.length, "con alguien dentro, no sale");
const who = a.got.find((m) => String(m).startsWith("here "))?.slice(5);
check(/^[0-9a-f]{16}$/.test(who) && !kb.includes(who) && !JSON.stringify(b.got).includes("Alice"), "Alice sabe quién es sin ver su clave, y su ficha no le llega al otro");
await b.close();
check((await all()).rows.length === 1, "al irse, vuelve a salir");
const alice = b.got.find(m => String(m).startsWith("here "))?.slice(5);
await a.card("Alice", { not: ["+" + who] });
check((await all(list, hex() + kb.slice(32))).rows[0]?.[4] === alice && !!alice, "Bob reconoce a Alice en otra sesión");
check((await all()).rows[0]?.length === 4, "el resto no recibe su identificador ni sus contactos");
await a.card("Alice");
check((await all(list, kb)).rows[0]?.length === 4, "al borrar a Bob deja de reconocerla");
const b2 = await new Client("/room/" + a.room, "guest", hex() + kb.slice(32)).ready;
await a.card("Alice", { not: [who] });
b2.send([1, 1, 0, 66]);  // ni caso al cierre
await nap(150);
check(!b2.open && a.got.at(-1) === "gone", "bloqueado, fuera, y lo que siga enviando no llega");
const b3 = await new Client("/room/" + a.room, "guest", hex() + kb.slice(32)).ready;
check(b3.code === 409, "y no vuelve, aunque reinicie el juego: " + b3.code);
const c = await new Client("/room/" + a.room, "guest").ready;
check(c.code === 101, "otro sí entra");
c.send(Buffer.concat([Buffer.from([3]), Buffer.from([list, "Falsa", 1, "x", 0].join("\n"))]));
await c.close();
check((await all()).rows[0]?.[2] === "Alice", "un invitado no puede cambiar la ficha");
await a.card("Alice", { busy: 1 });
check(!(await all()).rows.length, "si no puede recibir, no sale");
await a.card("Ali\tce\u202e<b>\u0007" + "x".repeat(99));
l = await all();
check(l.rows.length === 1 && l.rows[0].length === 4 && l.rows[0][2].startsWith("Alicebxxx") && l.rows[0][2].length === 40, "nombres raros, limpios y cortos: " + l.rows[0]?.[2].slice(0, 12));
for (const junk of [[3], [3, 10, 10, 10], Buffer.concat([Buffer.from([3]), crypto.randomBytes(9000)]), Buffer.from("\x03../x\nA\n1\nB\n0")]) a.send(junk);
await nap(150);
check(a.open && (await all()).rows.length === 1, "basura en la ficha: nada cambia");
for (let i = 0; i < 60; ++i) a.send(Buffer.concat([Buffer.from([3]), Buffer.from([list, "Prisa " + i, 1, "x", 0].join("\n"))]));
await nap(400);
l = await all();
check(l.rows.length === 1 && Number(l.rows[0][2].slice(6)) < 20, "60 fichas de golpe: a partir de ahí no hace caso (" + l.rows[0]?.[2] + ")");
await a.close();
check(!(await all()).rows.length, "sin baliza, fuera de la lista");
const many = [];
for (let i = 0; i < 4; ++i) many.push(await host("Spam " + i, {}, "2001:db8:1:2:" + i + "::1"));
check((await all()).rows.length === 3 && many[3].got.includes("unlisted") && many[3].open, "desde una misma casa, tres como mucho; la cuarta lo sabe y sigue con su código");
await many[0].close();
await many[3].card("Spam 3", { place: "Rivet City" });
check((await all()).rows.length === 3, "al quitarse una, cabe otra");
const crowd = await Promise.all(Array.from({ length: 40 }, (_, i) => host("P" + i, {}, "10.1.0." + i)));
await nap(300);
check((await all()).rows.length === 30, "con muchas, se enseñan 30");
for (const h of [...many, ...crowd, secret]) h.s?.destroy();
await nap(300);
check(!(await all()).rows.length, "y no queda ninguna");
check((await fetch(server.replace("ws", "http") + "/put", { method: "POST", body: "{}" }).then((r) => r.text())) === "F3Quest\n", "a la lista no se escribe desde fuera");
console.log(bad ? bad + " fallos" : "todo bien");
process.exit(bad ? 1 : 0);
