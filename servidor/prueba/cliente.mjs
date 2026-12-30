// Lo que comparten las pruebas de las salas
import http from "node:http";
import https from "node:https";
import crypto from "node:crypto";

export function bench(server) {
  const nap = (ms) => new Promise((r) => setTimeout(r, ms));
  let bad = 0;
  const check = (ok, what) => { console.log((ok ? "  bien  " : "  MAL   ") + what); if (!ok) ++bad; };
  const hex = () => crypto.randomBytes(16).toString("hex");
  const code = () => Array.from({ length: 5 }, () => "BCDFGHJKLMNPQRSTVWXYZ"[crypto.randomInt(21)]).join("");
  const list = "0000" + crypto.randomBytes(2).toString("hex") + "-5";  // una nueva cada vez
  const end = () => {
    console.log(bad ? bad + " fallos" : "todo bien");
    process.exit(bad ? 1 : 0);
  };

  // Un cliente mínimo: con las cabeceras del juego, que el WebSocket de Node no deja poner
  class Client {
    constructor(path, role, key = hex() + hex(), ip = "") {
      this.got = [], this.code = 0, this.open = false;
      this.ready = new Promise((done) => {
        const u = new URL(server.replace("ws", "http") + path);
        const r = (u.protocol === "https:" ? https : http).request({ host: u.hostname, port: u.port, path: u.pathname, headers: { Connection: "Upgrade", Upgrade: "websocket", "Sec-WebSocket-Version": 13,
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
      return nap(server.startsWith("wss") ? 700 : 150);
    }
    close() { this.s?.destroy(); return nap(server.startsWith("wss") ? 700 : 150); }
  }
  const all = async (which = list, key) => {
    const c = await new Client("/public/" + which, "guest", key).ready;
    await nap(server.startsWith("wss") ? 700 : 150);
    return { c, rows: (c.got[0] || "").split("\n").filter(Boolean).map((l) => l.split("\t")) };
  };
  return { nap, check, hex, code, list, end, Client, all };
}
