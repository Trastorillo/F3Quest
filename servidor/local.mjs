// Las mismas salas en este PC, para probar sin cuenta de Cloudflare: node servidor/local.mjs [puerto]
// Con DEV_KEY=<64 cifras> en el entorno, esa es la clave de Port Dev; y con F3_FAST=<n>, los plazos de Live Report van n veces más deprisa.
// salas.js va tal cual; aquí está lo poco de Cloudflare que usa, hecho con lo que trae Node.
import http from "node:http";
import crypto from "node:crypto";
import { DatabaseSync } from "node:sqlite";

const port = Number(process.argv[2] || 8787);
const delay = Number(process.argv[3] || 0);  // ms que tarda cada mensaje, para imitar internet
const NodeResponse = globalThis.Response;

globalThis.WebSocketPair = class {
  constructor() {
    const server = new Side();
    this[0] = { server };
    this[1] = server;
  }
};
globalThis.Response = class extends NodeResponse {
  constructor(body, init = {}) {
    super(body, init.status === 101 ? { ...init, status: 200 } : init);
    this.upgrade = init.status === 101 ? init.webSocket : null;
  }
};

// Un lado del WebSocket, el del servidor (RFC 6455)
class Side {
  constructor() {
    this.readyState = 1;
    this.tags = [];
    this.waiting = [];
  }
  accept() {}
  serializeAttachment(v) { this.note = structuredClone(v); }
  deserializeAttachment() { return this.note; }
  send(what) {
    if (this.readyState !== 1) throw new Error("closed");
    const text = typeof what === "string";
    this.frame(text ? 1 : 2, text ? Buffer.from(what) : Buffer.from(what));
  }
  close(code = 1000, why = "") {
    if (this.readyState >= 2 && this.closed) return;
    this.closed = true;
    this.readyState = 2;
    const b = Buffer.alloc(2);
    b.writeUInt16BE(code);
    this.frame(8, Buffer.concat([b, Buffer.from(why)]));
    setTimeout(() => this.socket?.end(), delay);
  }
  frame(op, data) {
    const head = data.length < 126 ? Buffer.from([0x80 | op, data.length]) : Buffer.from([0x80 | op, 126, data.length >> 8, data.length & 255]);
    const all = Buffer.concat([head, data]);
    if (!this.socket) this.waiting.push(all);
    else if (delay) setTimeout(() => this.socket.writable && this.socket.write(all), delay);
    else if (this.socket.writable) this.socket.write(all);
  }
  plug(socket, room, early) {
    this.socket = socket;
    this.waiting.splice(0).forEach((b) => socket.write(b));
    let buf = early, parts = [];
    let done = false;
    const over = () => {
      if (done) return;
      done = true;
      this.readyState = 2;
      room?.object.webSocketClose(this);
      this.readyState = 3;
      room?.sockets.delete(this);
      socket.destroy();
    };
    const read = (more) => {
      buf = Buffer.concat([buf, more]);
      for (;;) {
        if (buf.length < 2) return;
        let n = buf[1] & 127, at = 2;
        if (n === 126) { if (buf.length < 4) return; n = buf.readUInt16BE(2), at = 4; }
        else if (n === 127) return over();
        if (!(buf[1] & 128)) return over();  // el cliente siempre enmascara
        if (buf.length < at + 4 + n) return;
        const mask = buf.subarray(at, at + 4), data = Buffer.from(buf.subarray(at + 4, at + 4 + n)), op = buf[0] & 15, fin = buf[0] & 128;
        for (let i = 0; i < n; ++i) data[i] ^= mask[i & 3];
        buf = buf.subarray(at + 4 + n);
        if (op === 8) return over();
        if (op === 9) { this.frame(10, data); continue; }
        if (op === 10) continue;
        if (op) this.kind = op;
        parts.push(data);
        if (!fin) continue;
        const whole = Buffer.concat(parts);
        parts = [];
        room?.object.webSocketMessage(this, this.kind === 1 ? whole.toString() : new Uint8Array(whole).buffer);
      }
    };
    socket.on("data", read);
    socket.on("close", over).on("error", over).on("end", over);
    read(Buffer.alloc(0));
  }
}

const { default: worker, Room, Board, Desk, Count, DESK } = await import("./salas.js");
for (const k in DESK) DESK[k] /= Number(process.env.F3_FAST) || 1;
const rooms = new Map();
const boards = new Map();
const sqlite = () => {
  const db = new DatabaseSync(":memory:");
  return {
    exec(q, ...a) {
      const s = db.prepare(q), rows = /^SELECT/.test(q) ? s.all(...a) : (s.run(...a), []);
      return { toArray: () => rows };
    },
  };
};
const sockets = (home) => ({
  acceptWebSocket(ws, tags) { ws.tags = tags, ws.room = home, home.sockets.add(ws); },
  getWebSockets: (tag) => [...home.sockets].filter((ws) => !tag || ws.tags.includes(tag)),
  getTags: (ws) => ws.tags,
});
// De fuera llega tal cual; de dentro, como en Cloudflare
const inside = (o) => ({ fetch: (what, init) => o.fetch(typeof what === "string" ? new Request(what, init) : what) });
let desk, count;
const env = {
  DEV_KEY: process.env.DEV_KEY,
  DESKS: {
    idFromName: (n) => n,
    get() {
      if (!desk) {
        desk = { sockets: new Set() };
        let bell;
        const storage = {
          sql: sqlite(),
          async setAlarm(t) { clearTimeout(bell), bell = setTimeout(() => desk.object.alarm(), Math.max(0, t - Date.now())); },
          async deleteAlarm() { clearTimeout(bell); },
        };
        desk.object = new Desk({ ...sockets(desk), storage }, env);
      }
      return inside(desk.object);
    },
  },
  COUNTS: { idFromName: (n) => n, get: () => inside(count ||= new Count({ storage: { sql: sqlite() } })) },
  BOARDS: {
    idFromName: (n) => n,
    get(name) {
      if (!boards.has(name)) {
        boards.set(name, new Board({ storage: { sql: sqlite() } }));
      }
      return { fetch: (url, init) => boards.get(name).fetch(new Request(url, init)) };
    },
  },
  ROOMS: {
    idFromName: (n) => n,
    get(name) {
      if (!rooms.has(name)) {
        const room = { sockets: new Set() };
        room.object = new Room(sockets(room), env);
        rooms.set(name, room);
      }
      return inside(rooms.get(name).object);
    },
  },
};
const ask = (req) => worker.fetch(new Request("http://local" + req.url, { headers: Object.entries(req.headers).filter(([, v]) => typeof v === "string") }), env);

const server = http.createServer(async (req, res) => {
  const r = await ask(req);
  res.writeHead(r.status, Object.fromEntries(r.headers)).end(await r.text());
});
server.on("upgrade", async (req, socket, early) => {
  socket.setNoDelay(true);
  socket.on("error", () => {});
  // Request de Node no deja pasar Upgrade: se le da un objeto con lo que mira salas.js
  const r = await worker.fetch({ url: "http://local" + req.url, headers: { get: (h) => req.headers[h.toLowerCase()] ?? null } }, env);
  if (!r.upgrade) return socket.end(`HTTP/1.1 ${r.status} No\r\nContent-Length: 0\r\nConnection: close\r\n\r\n`);
  const accept = crypto.createHash("sha1").update(req.headers["sec-websocket-key"] + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").digest("base64");
  socket.write(`HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: ${accept}\r\n\r\n`);
  const side = r.upgrade.server;
  side.plug(socket, side.room, early);
});
server.listen(port, () => console.log(`salas en ws://localhost:${port}${delay ? `, con ${delay} ms` : ""}`));
