const ROOM_ID = /^[0-9a-f]{32}$/;
const ROOM_LIFETIME_MS = 3 * 60 * 60 * 1000;
const MAX_MESSAGE_BYTES = 4096;
const MAX_MESSAGES_PER_SECOND = 600;

function json(status, body) {
  return new Response(JSON.stringify(body) + '\n', {
    status,
    headers: { 'content-type': 'application/json; charset=utf-8', 'cache-control': 'no-store' },
  });
}

function authorized(request, env) {
  const expected = env.CREATE_TOKEN;
  const supplied = request.headers.get('authorization') || '';
  if (typeof expected !== 'string' || expected.length < 32 || !supplied.startsWith('Bearer ')) return false;
  const actual = supplied.slice(7);
  if (actual.length !== expected.length) return false;
  let difference = 0;
  for (let i = 0; i < expected.length; ++i) difference |= expected.charCodeAt(i) ^ actual.charCodeAt(i);
  return difference === 0;
}

function roomUrl(request, id) {
  const url = new URL(request.url);
  url.pathname = `/rooms/${id}`;
  url.search = '';
  return url;
}

export default {
  async fetch(request, env) {
    const url = new URL(request.url);
    if (url.pathname === '/rooms') {
      if (request.method !== 'POST') return json(405, { error: 'Use POST.' });
      if (!authorized(request, env)) return json(401, { error: 'Room creation is not authorized.' });
      if (!env.ROOMS || typeof env.ROOMS.idFromName !== 'function' || typeof env.ROOMS.get !== 'function') {
        return json(503, { error: 'This deployment has no ROOMS Durable Object binding. Configure the binding and NetplayRoom migration.' });
      }

      const id = crypto.randomUUID().replaceAll('-', '');
      const room = env.ROOMS.get(env.ROOMS.idFromName(id));
      const response = await room.fetch(new Request(new URL('/_create', url), { method: 'POST' }));
      if (!response.ok) return json(503, { error: 'The room could not be created.' });
      return json(201, { room: id, url: roomUrl(request, id).toString() });
    }

    const match = /^\/rooms\/([0-9a-f]{32})$/.exec(url.pathname);
    if (!match) return new Response('Not found.\n', { status: 404 });
    if (request.method !== 'GET' || request.headers.get('upgrade')?.toLowerCase() !== 'websocket') {
      return json(426, { error: 'Connect to this room with a WebSocket.' });
    }
    if (!env.ROOMS || typeof env.ROOMS.idFromName !== 'function' || typeof env.ROOMS.get !== 'function') {
      return json(503, { error: 'This deployment has no ROOMS Durable Object binding. Configure the binding and NetplayRoom migration.' });
    }

    const room = env.ROOMS.get(env.ROOMS.idFromName(match[1]));
    return room.fetch(request);
  },
};

export class NetplayRoom {
  constructor(ctx) {
    this.ctx = ctx;
  }

  async fetch(request) {
    if (new URL(request.url).pathname === '/_create' && request.method === 'POST') {
      const created = await this.ctx.storage.get('createdAt');
      if (created) return new Response('Room already exists.\n', { status: 409 });
      const now = Date.now();
      await this.ctx.storage.put({ createdAt: now, expiresAt: now + ROOM_LIFETIME_MS });
      await this.ctx.storage.setAlarm(now + ROOM_LIFETIME_MS);
      return new Response('Created.\n', { status: 201 });
    }

    const expiresAt = await this.ctx.storage.get('expiresAt');
    if (!expiresAt || Date.now() >= expiresAt) return new Response('Room not found.\n', { status: 404 });
    if (request.method !== 'GET' || request.headers.get('upgrade')?.toLowerCase() !== 'websocket') {
      return new Response('WebSocket upgrade required.\n', { status: 426 });
    }

    const sockets = this.ctx.getWebSockets().filter((socket) => socket.readyState === WebSocket.OPEN);
    if (sockets.length >= 2) return new Response('Room is full.\n', { status: 409 });

    const pair = new WebSocketPair();
    const client = pair[0];
    const server = pair[1];
    const player = sockets.length;
    this.ctx.acceptWebSocket(server, [`player:${player}`]);
    server.serializeAttachment({ player, windowStartedAt: Date.now(), messagesInWindow: 0 });

    const ready = JSON.stringify({ type: player === 0 ? 'waiting' : 'paired', player, players: player + 1 });
    server.send(ready);
    if (player === 1) {
      for (const socket of sockets) socket.send(JSON.stringify({ type: 'paired', player: 0, players: 2 }));
    }

    return new Response(null, { status: 101, webSocket: client });
  }

  webSocketMessage(socket, message) {
    const attachment = socket.deserializeAttachment();
    const now = Date.now();
    if (now - attachment.windowStartedAt >= 1000) {
      attachment.windowStartedAt = now;
      attachment.messagesInWindow = 0;
    }
    attachment.messagesInWindow += 1;
    socket.serializeAttachment(attachment);

    if (typeof message === 'string') {
      socket.close(1003, 'Binary messages only.');
      return;
    }
    const size = message instanceof ArrayBuffer ? message.byteLength : message?.byteLength;
    if (!Number.isSafeInteger(size) || size === 0 || size > MAX_MESSAGE_BYTES) {
      socket.close(1009, 'Invalid message size.');
      return;
    }
    if (attachment.messagesInWindow > MAX_MESSAGES_PER_SECOND) {
      socket.close(1008, 'Message rate exceeded.');
      return;
    }

    const other = this.ctx.getWebSockets().find((candidate) =>
      candidate !== socket && candidate.readyState === WebSocket.OPEN);
    if (!other) {
      socket.close(1008, 'The other player disconnected.');
      return;
    }
    if (other.bufferedAmount > 64 * 1024) {
      socket.close(1013, 'The other player is not keeping up.');
      return;
    }
    other.send(message);
  }

  webSocketClose(socket) {
    const notice = JSON.stringify({ type: 'peer-left' });
    for (const other of this.ctx.getWebSockets()) {
      if (other !== socket && other.readyState === WebSocket.OPEN) other.send(notice);
    }
  }

  webSocketError(socket) {
    try { socket.close(1011, 'Relay error.'); } catch {}
  }

  async alarm() {
    for (const socket of this.ctx.getWebSockets()) {
      try { socket.close(1001, 'Room expired.'); } catch {}
    }
    await this.ctx.storage.deleteAll();
  }
}
