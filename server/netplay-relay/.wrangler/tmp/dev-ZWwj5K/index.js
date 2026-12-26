var __defProp = Object.defineProperty;
var __name = (target, value) => __defProp(target, "name", { value, configurable: true });

// src/index.js
var ROOM_LIFETIME_MS = 3 * 60 * 60 * 1e3;
var MAX_MESSAGE_BYTES = 4096;
var MAX_MESSAGES_PER_SECOND = 600;
function json(status, body) {
  return new Response(JSON.stringify(body) + "\n", {
    status,
    headers: { "content-type": "application/json; charset=utf-8", "cache-control": "no-store" }
  });
}
__name(json, "json");
function authorized(request, env) {
  const expected = env.CREATE_TOKEN;
  const supplied = request.headers.get("authorization") || "";
  if (typeof expected !== "string" || expected.length < 32 || !supplied.startsWith("Bearer ")) return false;
  const actual = supplied.slice(7);
  if (actual.length !== expected.length) return false;
  let difference = 0;
  for (let i = 0; i < expected.length; ++i) difference |= expected.charCodeAt(i) ^ actual.charCodeAt(i);
  return difference === 0;
}
__name(authorized, "authorized");
function roomUrl(request, id) {
  const url = new URL(request.url);
  url.pathname = `/rooms/${id}`;
  url.search = "";
  return url;
}
__name(roomUrl, "roomUrl");
var src_default = {
  async fetch(request, env) {
    const url = new URL(request.url);
    if (url.pathname === "/rooms") {
      if (request.method !== "POST") return json(405, { error: "Use POST." });
      if (!authorized(request, env)) return json(401, { error: "Room creation is not authorized." });
      const id = crypto.randomUUID().replaceAll("-", "");
      const room2 = env.ROOMS.get(env.ROOMS.idFromName(id));
      const response = await room2.fetch(new Request(new URL("/_create", url), { method: "POST" }));
      if (!response.ok) return json(503, { error: "The room could not be created." });
      return json(201, { room: id, url: roomUrl(request, id).toString() });
    }
    const match = /^\/rooms\/([0-9a-f]{32})$/.exec(url.pathname);
    if (!match) return new Response("Not found.\n", { status: 404 });
    if (request.method !== "GET" || request.headers.get("upgrade")?.toLowerCase() !== "websocket") {
      return json(426, { error: "Connect to this room with a WebSocket." });
    }
    const room = env.ROOMS.get(env.ROOMS.idFromName(match[1]));
    return room.fetch(request);
  }
};
var NetplayRoom = class {
  static {
    __name(this, "NetplayRoom");
  }
  constructor(ctx) {
    this.ctx = ctx;
  }
  async fetch(request) {
    if (new URL(request.url).pathname === "/_create" && request.method === "POST") {
      const created = await this.ctx.storage.get("createdAt");
      if (created) return new Response("Room already exists.\n", { status: 409 });
      const now = Date.now();
      await this.ctx.storage.put({ createdAt: now, expiresAt: now + ROOM_LIFETIME_MS });
      await this.ctx.storage.setAlarm(now + ROOM_LIFETIME_MS);
      return new Response("Created.\n", { status: 201 });
    }
    const expiresAt = await this.ctx.storage.get("expiresAt");
    if (!expiresAt || Date.now() >= expiresAt) return new Response("Room not found.\n", { status: 404 });
    if (request.method !== "GET" || request.headers.get("upgrade")?.toLowerCase() !== "websocket") {
      return new Response("WebSocket upgrade required.\n", { status: 426 });
    }
    const sockets = this.ctx.getWebSockets().filter((socket) => socket.readyState === WebSocket.OPEN);
    if (sockets.length >= 2) return new Response("Room is full.\n", { status: 409 });
    const pair = new WebSocketPair();
    const client = pair[0];
    const server = pair[1];
    const player = sockets.length;
    this.ctx.acceptWebSocket(server, [`player:${player}`]);
    server.serializeAttachment({ player, windowStartedAt: Date.now(), messagesInWindow: 0 });
    const ready = JSON.stringify({ type: player === 0 ? "waiting" : "paired", player, players: player + 1 });
    server.send(ready);
    if (player === 1) {
      for (const socket of sockets) socket.send(JSON.stringify({ type: "paired", player: 0, players: 2 }));
    }
    return new Response(null, { status: 101, webSocket: client });
  }
  webSocketMessage(socket, message) {
    const attachment = socket.deserializeAttachment();
    const now = Date.now();
    if (now - attachment.windowStartedAt >= 1e3) {
      attachment.windowStartedAt = now;
      attachment.messagesInWindow = 0;
    }
    attachment.messagesInWindow += 1;
    socket.serializeAttachment(attachment);
    if (typeof message === "string") {
      socket.close(1003, "Binary messages only.");
      return;
    }
    const size = message instanceof ArrayBuffer ? message.byteLength : message?.byteLength;
    if (!Number.isSafeInteger(size) || size === 0 || size > MAX_MESSAGE_BYTES) {
      socket.close(1009, "Invalid message size.");
      return;
    }
    if (attachment.messagesInWindow > MAX_MESSAGES_PER_SECOND) {
      socket.close(1008, "Message rate exceeded.");
      return;
    }
    const other = this.ctx.getWebSockets().find((candidate) => candidate !== socket && candidate.readyState === WebSocket.OPEN);
    if (!other) {
      socket.close(1008, "The other player disconnected.");
      return;
    }
    if (other.bufferedAmount > 64 * 1024) {
      socket.close(1013, "The other player is not keeping up.");
      return;
    }
    other.send(message);
  }
  webSocketClose(socket) {
    const notice = JSON.stringify({ type: "peer-left" });
    for (const other of this.ctx.getWebSockets()) {
      if (other !== socket && other.readyState === WebSocket.OPEN) other.send(notice);
    }
  }
  webSocketError(socket) {
    try {
      socket.close(1011, "Relay error.");
    } catch {
    }
  }
  async alarm() {
    for (const socket of this.ctx.getWebSockets()) {
      try {
        socket.close(1001, "Room expired.");
      } catch {
      }
    }
    await this.ctx.storage.deleteAll();
  }
};

// ../../../../../.npm/_npx/32026684e21afda6/node_modules/wrangler/templates/middleware/middleware-ensure-req-body-drained.ts
var drainBody = /* @__PURE__ */ __name(async (request, env, _ctx, middlewareCtx) => {
  try {
    return await middlewareCtx.next(request, env);
  } finally {
    try {
      if (request.body !== null && !request.bodyUsed) {
        const reader = request.body.getReader();
        while (!(await reader.read()).done) {
        }
      }
    } catch (e) {
      console.error("Failed to drain the unused request body.", e);
    }
  }
}, "drainBody");
var middleware_ensure_req_body_drained_default = drainBody;

// ../../../../../.npm/_npx/32026684e21afda6/node_modules/wrangler/templates/middleware/middleware-miniflare3-json-error.ts
function reduceError(e) {
  return {
    name: e?.name,
    message: e?.message ?? String(e),
    stack: e?.stack,
    cause: e?.cause === void 0 ? void 0 : reduceError(e.cause)
  };
}
__name(reduceError, "reduceError");
var jsonError = /* @__PURE__ */ __name(async (request, env, _ctx, middlewareCtx) => {
  try {
    return await middlewareCtx.next(request, env);
  } catch (e) {
    const error = reduceError(e);
    const body = JSON.stringify(error);
    const headers = {
      "Content-Type": "application/json",
      "MF-Experimental-Error-Stack": "true"
    };
    const encoded = encodeURIComponent(body);
    if (encoded.length <= 8192) {
      headers["MF-Experimental-Error-Stack-Payload"] = encoded;
    }
    return new Response(body, { status: 500, headers });
  }
}, "jsonError");
var middleware_miniflare3_json_error_default = jsonError;

// .wrangler/tmp/bundle-huiLF5/middleware-insertion-facade.js
var __INTERNAL_WRANGLER_MIDDLEWARE__ = [
  middleware_ensure_req_body_drained_default,
  middleware_miniflare3_json_error_default
];
var middleware_insertion_facade_default = src_default;

// ../../../../../.npm/_npx/32026684e21afda6/node_modules/wrangler/templates/middleware/common.ts
var __facade_middleware__ = [];
function __facade_register__(...args) {
  __facade_middleware__.push(...args.flat());
}
__name(__facade_register__, "__facade_register__");
function __facade_invokeChain__(request, env, ctx, dispatch, middlewareChain) {
  const [head, ...tail] = middlewareChain;
  const middlewareCtx = {
    dispatch,
    next(newRequest, newEnv) {
      return __facade_invokeChain__(newRequest, newEnv, ctx, dispatch, tail);
    }
  };
  return head(request, env, ctx, middlewareCtx);
}
__name(__facade_invokeChain__, "__facade_invokeChain__");
function __facade_invoke__(request, env, ctx, dispatch, finalMiddleware) {
  return __facade_invokeChain__(request, env, ctx, dispatch, [
    ...__facade_middleware__,
    finalMiddleware
  ]);
}
__name(__facade_invoke__, "__facade_invoke__");

// .wrangler/tmp/bundle-huiLF5/middleware-loader.entry.ts
var __Facade_ScheduledController__ = class ___Facade_ScheduledController__ {
  constructor(scheduledTime, cron, noRetry) {
    this.scheduledTime = scheduledTime;
    this.cron = cron;
    this.#noRetry = noRetry;
  }
  scheduledTime;
  cron;
  static {
    __name(this, "__Facade_ScheduledController__");
  }
  #noRetry;
  noRetry() {
    if (!(this instanceof ___Facade_ScheduledController__)) {
      throw new TypeError("Illegal invocation");
    }
    this.#noRetry();
  }
};
function wrapExportedHandler(worker) {
  if (__INTERNAL_WRANGLER_MIDDLEWARE__ === void 0 || __INTERNAL_WRANGLER_MIDDLEWARE__.length === 0) {
    return worker;
  }
  for (const middleware of __INTERNAL_WRANGLER_MIDDLEWARE__) {
    __facade_register__(middleware);
  }
  const fetchDispatcher = /* @__PURE__ */ __name(function(request, env, ctx) {
    if (worker.fetch === void 0) {
      throw new Error("Handler does not export a fetch() function.");
    }
    return worker.fetch(request, env, ctx);
  }, "fetchDispatcher");
  return {
    ...worker,
    fetch(request, env, ctx) {
      const dispatcher = /* @__PURE__ */ __name(function(type, init) {
        if (type === "scheduled" && worker.scheduled !== void 0) {
          const controller = new __Facade_ScheduledController__(
            Date.now(),
            init.cron ?? "",
            () => {
            }
          );
          return worker.scheduled(controller, env, ctx);
        }
      }, "dispatcher");
      return __facade_invoke__(request, env, ctx, dispatcher, fetchDispatcher);
    }
  };
}
__name(wrapExportedHandler, "wrapExportedHandler");
function wrapWorkerEntrypoint(klass) {
  if (__INTERNAL_WRANGLER_MIDDLEWARE__ === void 0 || __INTERNAL_WRANGLER_MIDDLEWARE__.length === 0) {
    return klass;
  }
  for (const middleware of __INTERNAL_WRANGLER_MIDDLEWARE__) {
    __facade_register__(middleware);
  }
  return class extends klass {
    #fetchDispatcher = /* @__PURE__ */ __name((request, env, ctx) => {
      this.env = env;
      this.ctx = ctx;
      if (super.fetch === void 0) {
        throw new Error("Entrypoint class does not define a fetch() function.");
      }
      return super.fetch(request);
    }, "#fetchDispatcher");
    #dispatcher = /* @__PURE__ */ __name((type, init) => {
      if (type === "scheduled" && super.scheduled !== void 0) {
        const controller = new __Facade_ScheduledController__(
          Date.now(),
          init.cron ?? "",
          () => {
          }
        );
        return super.scheduled(controller);
      }
    }, "#dispatcher");
    fetch(request) {
      return __facade_invoke__(
        request,
        this.env,
        this.ctx,
        this.#dispatcher,
        this.#fetchDispatcher
      );
    }
  };
}
__name(wrapWorkerEntrypoint, "wrapWorkerEntrypoint");
var WRAPPED_ENTRY;
if (typeof middleware_insertion_facade_default === "object") {
  WRAPPED_ENTRY = wrapExportedHandler(middleware_insertion_facade_default);
} else if (typeof middleware_insertion_facade_default === "function") {
  WRAPPED_ENTRY = wrapWorkerEntrypoint(middleware_insertion_facade_default);
}
var middleware_loader_entry_default = WRAPPED_ENTRY;
export {
  NetplayRoom,
  __INTERNAL_WRANGLER_MIDDLEWARE__,
  middleware_loader_entry_default as default
};
//# sourceMappingURL=index.js.map
