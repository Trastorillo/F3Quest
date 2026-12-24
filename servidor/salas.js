// Salas de F3Quest: pasa a unas gafas lo que dicen las otras, y nada más (Cloudflare Workers, plan gratuito).
//
//   wss://<servidor>/room/<CÓDIGO>     cinco letras, sin vocales (no salen palabras) y en mayúsculas
//   X-F3-Role: host | guest            quien ha puesto la baliza, o quien ha escrito el código
//   X-F3-Key: 32 cifras hexadecimales  al azar en cada arranque: quien vuelve de un corte ocupa su propio sitio
//
// En una sala caben dos: uno que la abre y uno que entra. Lo que envía uno (mensajes binarios) le llega al otro. El servidor
// solo dice "here" y "gone", cuando el otro llega o se va. No guarda ni apunta nada.
// Respuestas sin entrar: 404 no hay nadie con ese código; 409 el sitio está ocupado; 400 y 426, no es F3Quest.

const ROOM = /^\/room\/([BCDFGHJKLMNPQRSTVWXYZ]{5})$/;
const BIGGEST = 16384;   // bytes por mensaje
const SILENT = 15000;    // ms: un invitado habla cada segundo; callado tanto tiempo, ya no está
const OPEN = 1;

export default {
  async fetch(request, env) {
    const room = new URL(request.url).pathname.match(ROOM);
    if (!room) return new Response("F3Quest\n");
    if ((request.headers.get("Upgrade") || "").toLowerCase() !== "websocket") return new Response("websocket\n", { status: 426 });
    if (!/^(host|guest)$/.test(request.headers.get("X-F3-Role") || "") || !/^[0-9a-f]{32}$/.test(request.headers.get("X-F3-Key") || ""))
      return new Response("role, key\n", { status: 400 });
    return env.ROOMS.get(env.ROOMS.idFromName(room[1])).fetch(request);
  },
};

export class Room {
  constructor(ctx) {
    this.ctx = ctx;
    this.heard = new Map();  // cuándo habló cada uno. Se olvida si la sala se duerme, que es que no hablaba nadie
  }

  in(role) {
    return this.ctx.getWebSockets(role).filter((ws) => ws.readyState === OPEN);
  }

  async fetch(request) {
    const role = request.headers.get("X-F3-Role");
    const key = request.headers.get("X-F3-Key");
    const other = role === "host" ? "guest" : "host";
    const there = this.in(role);
    const mine = there.filter((ws) => ws.deserializeAttachment() === key);
    const taken = there.filter((ws) => !mine.includes(ws));
    const gone = role === "guest" ? taken.filter((ws) => Date.now() - (this.heard.get(ws) || 0) > SILENT) : [];
    if (taken.length > gone.length) return new Response("taken\n", { status: 409 });
    if (role === "guest" && !this.in("host").length) return new Response("nobody\n", { status: 404 });

    const [client, server] = Object.values(new WebSocketPair());
    this.ctx.acceptWebSocket(server, [role]);
    server.serializeAttachment(key);
    this.heard.set(server, Date.now());
    for (const ws of [...mine, ...gone]) shut(ws, 4000, "replaced");
    for (const ws of this.in(other)) say(ws, "here");
    if (this.in(other).length) say(server, "here");
    return new Response(null, { status: 101, webSocket: client });
  }

  webSocketMessage(ws, message) {
    if (typeof message === "string" || message.byteLength > BIGGEST) return;
    this.heard.set(ws, Date.now());
    for (const to of this.in(this.ctx.getTags(ws)[0] === "host" ? "guest" : "host")) say(to, message);
  }

  webSocketClose(ws) {
    this.left(ws);
  }

  webSocketError(ws) {
    this.left(ws);
  }

  left(ws) {
    this.heard.delete(ws);
    const role = this.ctx.getTags(ws)[0];
    shut(ws, 1000, "bye");
    if (this.in(role).some((o) => o !== ws)) return;  // ya ha vuelto por otra conexión
    for (const to of this.in(role === "host" ? "guest" : "host")) say(to, "gone");
  }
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
