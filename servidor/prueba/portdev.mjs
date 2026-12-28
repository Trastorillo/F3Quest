// Port Dev y los Live Report, contra las salas en marcha con su clave y los plazos 600 veces más cortos:
//   DEV_KEY=<64 cifras> F3_FAST=600 node servidor/local.mjs 8788 & DEV_KEY=<las mismas> node servidor/prueba/portdev.mjs ws://localhost:8788
import http from "node:http";
import crypto from "node:crypto";

const server = process.argv[2] || "ws://localhost:8787";
const nap = (ms) => new Promise((r) => setTimeout(r, ms));
let bad = 0;
const check = (ok, what) => { console.log((ok ? "  bien  " : "  MAL   ") + what); if (!ok) ++bad; };
const hex = () => crypto.randomBytes(16).toString("hex");
const code = () => Array.from({ length: 5 }, () => "BCDFGHJKLMNPQRSTVWXYZ"[crypto.randomInt(21)]).join("");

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

const clave = process.env.DEV_KEY, list = "00001234-7";
const me = hex(), key = () => hex() + me;               // Trasto: siempre las mismas gafas
let homes = 0;
const status = async (k) => { const c = await new Client("/dev", "guest", k).ready; await nap(60); return c.got[0]; };
const desk = async (k = key() + clave, on = list) => {
  const d = await new Client("/dev", "host", k).ready;
  if (d.open && on) d.send("on\n" + on);
  await nap(60);
  return d;
};
const report = async (name, o = {}) => {
  const room = o.room || code(), k = o.key || hex() + hex(), p = await new Client("/room/" + room, "host", k, o.ip || "10.0.0." + ++homes).ready;
  p.room = room, p.key = k, p.ip = o.ip || "10.0.0." + homes;
  p.ask = (n = name) => { p.send(Buffer.concat([Buffer.from([4]), Buffer.from([o.list || list, n, 7, "Megaton", "2.3.0", "3c", 10, -20, 30].join("\n"))])); return nap(80); };
  await p.ask();
  return p;
};
const last = (c) => c.got.at(-1);

console.log("La clave");
check(await status() === "closed", "sin Port Dev, no se puede");
check((await new Client("/dev", "host", hex() + hex() + hex() + hex()).ready).code === 403, "con otra clave no se entra");
check((await new Client("/dev", "host").ready).code === 403, "ni sin ella");
check((await new Client("/dev", "host", key() + clave.slice(1)).ready).code === 400, "ni con un trozo");
let d = await desk();
check(d.open && last(d) === "report", "con la suya, sí, y no hay ninguno");
const [w, l, who] = (await status()).split("\t");
check(w === "open" && l === list && /^[0-9a-f]{16}$/.test(who) && !me.includes(who), "los demás ven que está, y con qué datos");

console.log("La insignia");
const room = code(), host = await new Client("/room/" + room, "host").ready;
let g = await new Client("/room/" + room, "guest", key() + clave).ready;
await nap(60);
check(last(host) === "here " + who + " dev", "al entrar: " + last(host));
await g.close();
g = await new Client("/room/" + room, "guest", key() + hex() + hex()).ready;
await nap(60);
check(last(host) === "here " + who, "con una clave falsa entra, sin insignia");
await g.close(), await host.close();
const own = await new Client("/room/" + room, "host", key() + clave).ready;
g = await new Client("/room/" + room, "guest").ready;
await nap(60);
check(last(g) === "here " + who + " dev", "y si es él quien abre la sala, también");
await g.close();
for (const n of ["Port Dev", "P0RT_DEV", "xX port-dev Xx", "\uff30ort D\u00e9v"]) {
  const h = await new Client("/room/" + code(), "host", undefined, "10.9.0." + ++homes).ready;
  h.send(Buffer.concat([Buffer.from([3]), Buffer.from([list, n, 1, "x", 0].join("\n"))]));
  await nap(60);
  const c = await new Client("/public/" + list, "guest").ready;
  await nap(60);
  check(c.got[0].split("\t")[2] === "Player", "nadie sale en la lista como " + n);
  await h.close();
}
await own.close();

console.log("Un Live Report");
const a = await report("Port Dev");
check(last(a) === "report ok", "Alice lo manda");
const f = last(d).split("\t");
check(f.join() === ["report", a.room, f[2], 7, "Player", "Megaton", "2.3.0", "3c", 10, -20, 30].join(), "le llega a él: " + f.slice(3).join(" "));
check(await status() === "busy", "los demás ven que está ocupado");
const b = await report("Bob");
check(last(b) === "report busy", "y otro no cabe");
check((await new Client("/room/" + a.room, "guest").ready).code === 404, "en esa sala no entra nadie más");
check((await new Client("/room/" + a.room, "guest", key() + hex() + hex()).ready).code === 404, "ni con una clave falsa");
g = await new Client("/room/" + a.room, "guest", key() + clave).ready;
await nap(60);
check(g.open && last(a) === "here " + who + " dev", "Port Dev sí");
for (let n = 0; n < 4; ++n) await nap(300), await a.ask();
check(await status() === "busy" && last(a).startsWith("here"), "mientras esté allí, no caduca");
a.send([0, 1, 0, 65]), await nap(60);
check(Buffer.isBuffer(last(g)) && last(g).length === 4, "y se hablan");
await g.close();
a.send([4]), await nap(60);
check(last(d) === "report" && (await status()).startsWith("open"), "Alice lo retira y queda libre");
const again = await report("Ann");
again.send([4]), await nap(60), await again.ask();
check(/^report wait \d+$/.test(last(again)), "otro seguido del mismo, no: " + last(again));
const twin = await report("Alice", { ip: again.ip });
check(/^report wait/.test(last(twin)), "ni con otras gafas desde la misma casa");
for (const x of [a, b, again, twin]) await x.close();
await nap(1600);

console.log("Lo que caduca");
const c = await report("Carol", { list: "00009999-7" });
check(last(c) === "report other", "con otros datos no ocupa el sitio");
await c.close();
const e = await report("Eve");
check(last(e) === "report ok", "Eve lo manda");
await nap(1200);
check(last(e) === "report no" && last(d) === "report", "a los diez minutos sin que vaya, se le dice");
await e.close();
let h = await report("Hal");
h.s.destroy();
await nap(40);
h = await report("Hal", { room: h.room, key: h.key, ip: h.ip });
check(last(h) === "report ok" || !h.got.length, "si se corta y vuelve enseguida, sigue siendo el suyo");
await nap(250);
check(await status() === "busy", "y no caduca");
await h.close(), await nap(200);
check((await status()).startsWith("open"), "si no vuelve en un minuto, queda libre");
const i = await report("Ivy");
d.send("done\n" + e.room), await nap(60);
check(await status() === "busy", "acabar uno de antes no quita el de ahora");
d.send("done\n" + i.room), await nap(80);
check(last(i) === "report no" && (await status()).startsWith("open"), "Port Dev dice que no puede");
await i.close();
const j = await report("Jan");
await d.close();
d = await desk();
check(last(d).startsWith("report\t" + j.room), "Port Dev se corta, vuelve, y ahí sigue");
await d.close(), await nap(350);
check(last(j) === "report off" && await status() === "closed", "si no vuelve en dos minutos, se acaba");
d = await desk();
await j.ask();
check(last(j) === "report ok", "y Jan puede volver a probar enseguida");
d.send("block\n" + j.room), await nap(80);
check(last(j) === "report no" && await status(j.key) === "closed" && (await status()).startsWith("open"), "a quien se bloquea ya no le sale");
await j.ask();
check(last(j) === "report closed", "ni puede");
d.send("unblock"), await nap(80);
check((await status(j.key)).startsWith("open"), "hasta que se le desbloquea");
const k = await report("Kim");
d.send("off"), await nap(80);
check(last(k) === "report off" && await status() === "closed", "Port Dev los apaga");
d.send("on\n" + list), await nap(80);
const d2 = await desk();
check(!d.open && d2.open && (await status()).startsWith("open"), "con otras gafas suyas, manda la última");
for (const junk of ["", "on\n../x", "\u0000\u0001", "x".repeat(9000)]) d2.send(junk);
k.send(Buffer.concat([Buffer.from([4]), crypto.randomBytes(5000)])), await nap(80);
check(d2.open && k.open && (await status()).startsWith("open"), "con basura no pasa nada");
for (const p of ["status", "ask", "told"]) check((await fetch(server.replace("ws", "http") + "/" + p, { method: "POST", body: "{}" }).then((r) => r.text())) === "F3Quest\n", "a /" + p + " no se llega desde fuera");
console.log(bad ? bad + " fallos" : "todo bien");
process.exit(bad ? 1 : 0);
