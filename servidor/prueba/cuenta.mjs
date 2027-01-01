// La cuenta de cada día: node servidor/prueba/cuenta.mjs ws://localhost:8787
import { DatabaseSync } from "node:sqlite";
import { bench } from "./cliente.mjs";
import { Count } from "../salas.js";

const server = process.argv[2] || "ws://localhost:8787";
const { nap, check, hex, code, list, end, Client, all } = bench(server);
const stats = async () => {
  const r = await fetch(server.replace("ws", "http") + "/stats"), html = await r.text();
  const row = html.match(/\(hoy\)<\/th>((<td>\d+<\/td>)+)/);
  return { html, type: r.headers.get("Content-Type"), now: row ? [...row[1].matchAll(/\d+/g)].map((m) => Number(m[0])) : [0, 0, 0, 0, 0] };
};
let was = (await stats()).now;
const added = async () => {
  await nap(300);
  const now = (await stats()).now, d = now.map((n, i) => n - was[i]).join();
  was = now;
  return d;
};
const enter = (path, role, key) => new Client(path, role, key).ready;
const ka = hex() + hex(), kb = hex() + hex(), kc = hex() + hex(), room = "/room/" + code();

check((await stats()).type.startsWith("text/html"), "la página se abre en el navegador");
await all(list + "/4", ka);
check(await added() === "1,0,0,0,0", "mirar las balizas: un jugador");
await all(list + "/4", ka);
check(await added() === "0,0,0,0,0", "otra vez, el mismo");
const a = await enter(room, "host", ka);
check(await added() === "0,1,0,0,0", "pone una baliza");
await enter(room, "guest", hex() + hex().replace(/./g, "0")).then((c) => c.close());
check(await added() === "1,0,1,0,1", "entra alguien: una partida y una visita");
const b = await enter(room, "guest", kb);
await b.close();
const again = await enter(room, "guest", hex() + kb.slice(32));
check(await added() === "1,0,0,0,1", "otro en la misma sala, que se corta y vuelve: una visita más");
await again.close(), await a.close();
check((await enter("/room/" + code(), "guest", kc)).code === 404 && await added() === "0,0,0,0,0", "un código que no es: nada");

const party = "/room/" + code(), h = await enter(party, "host", ka);
await h.card("Alice", { not: ["*campaign"] });
const c = await enter(party, "guest", kc);
check(await added() === "1,1,1,1,1", "una campaña cuenta como partida y como campaña");
await c.close(), await h.close();
const { html } = await stats();
check(![ka, kb, kc].some((k) => html.includes(k.slice(32))) && !html.includes("Alice") && !html.includes(room.slice(6)), "en la página no sale nadie, ni ninguna sala");

// El cambio de día, con un reloj propio
const db = new DatabaseSync(":memory:");
const sql = { exec(q, ...v) { const s = db.prepare(q), rows = /^SELECT/.test(q) ? s.all(...v) : (s.run(...v), []); return { toArray: () => rows }; } };
const count = new Count({ storage: { sql } });
const see = (b) => count.fetch(new Request("https://count/seen", { method: "POST", body: JSON.stringify(b) }));
count.today = () => "2027-01-01";
await see({ player: "x" }), await see({ player: "x" }), await see({ player: "y" });
const before = sql.exec("SELECT * FROM seen").toArray(), salt = sql.exec("SELECT salt FROM salt").toArray()[0].salt;
check(before.length === 2 && !before.some((r) => r.id === "x" || r.id === "y"), "de cada uno se apunta un resumen, y no quién es");
count.today = () => "2027-01-02";
await see({ player: "x" });
const after = sql.exec("SELECT * FROM seen").toArray(), salts = sql.exec("SELECT salt FROM salt").toArray();
check(after.length === 1 && !before.some((r) => r.id === after[0].id) && salts.length === 1 && salts[0].salt !== salt, "al día siguiente se borran los resúmenes y la sal");
check(sql.exec("SELECT players FROM days ORDER BY day").toArray().map((r) => r.players).join() === "2,1", "y quedan los totales de cada día");
end();
