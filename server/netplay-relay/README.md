# Netplay WebSocket relay prototype

This Cloudflare Worker and Durable Object pair two WebSocket clients and forward their binary messages. It is an experimental relay service; it is **not yet used by `ps2run`**. The native runner still uses the existing librats peer-to-peer transport. In particular, this service does not speak librats' wire protocol, and deploying it alone will not make the current in-game netplay connect through the server.

Gitlip can host this only if its deployment provisions the `ROOMS` Durable Object binding and `NetplayRoom` class migration from `wrangler.jsonc`. A reported Gitlip deployment ignored both `durable_objects` and `migrations`, so that upload was not a working relay deployment. The Worker returns `503` with a configuration error when the binding is missing. There is no reliable stateless fallback: separate Worker instances cannot share room membership or forward messages to one another. Deploy directly with Wrangler if Gitlip cannot preserve these settings.

## Deploy

If Gitlip explicitly supports Durable Object bindings and migrations, import this directory there and verify the binding is present after deployment. Otherwise deploy it directly with Wrangler. Configure a secret of at least 32 characters named `CREATE_TOKEN` before opening room creation to the Internet. For Wrangler:

```sh
openssl rand -hex 32
npx wrangler secret put CREATE_TOKEN
npx wrangler deploy
```

Room creation is `POST /rooms` with the configured secret in the HTTP Authorization header. A successful response contains an opaque 128-bit room id and a URL for both players to connect to with a WebSocket. The room accepts two connections, forwards binary messages up to 4096 bytes, rejects text messages, and expires three hours after creation. Messages are rate-limited to 600 per second per connection. The relay does not authenticate players or encrypt forwarded application messages; use TLS (`wss://`) and do not send secrets or untrusted game state through a public deployment. The creation token is an administrative gate, not a player credential.

The room's random id acts as a temporary join credential: anyone who learns it can join if a slot is open. Do not publish room URLs. Deployments intended for public use still need operational rate limiting, monitoring and abuse controls appropriate to their host.

## Test against a local or deployed Worker

Use Node.js 22 or newer and start the Worker locally in one terminal:

```sh
cd server/netplay-relay
CREATE_TOKEN="$(openssl rand -hex 32)"
npx wrangler dev --local --var "CREATE_TOKEN:$CREATE_TOKEN"
```

In another terminal, set `NETPLAY_RELAY_CREATE_TOKEN` to the same secret used to start the local Worker:

```sh
NETPLAY_RELAY_CREATE_TOKEN='<configured secret>' node --test server/netplay-relay/tests/relay.test.mjs
```

To test a deployed Worker instead, set `NETPLAY_RELAY_URL` to its HTTPS base URL. The test verifies required authorization, two-player pairing, binary forwarding, and refusal of a third player.
