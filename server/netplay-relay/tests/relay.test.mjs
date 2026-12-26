import assert from 'node:assert/strict';
import { after, test } from 'node:test';

const baseUrl = process.env.NETPLAY_RELAY_URL || 'http://127.0.0.1:8788';
const createToken = process.env.NETPLAY_RELAY_CREATE_TOKEN;
const sockets = new Set();
const messageReaders = new WeakMap();

function nextMessage(socket) {
  return messageReaders.get(socket)();
}

function connect(url) {
  const socket = new WebSocket(url);
  socket.binaryType = 'arraybuffer';
  sockets.add(socket);
  const pending = [];
  const waiting = [];
  socket.addEventListener('message', (event) => {
    if (waiting.length) waiting.shift()(event.data);
    else pending.push(event.data);
  });
  messageReaders.set(socket, () => {
    if (pending.length) return Promise.resolve(pending.shift());
    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => reject(new Error('Timed out waiting for a WebSocket message.')), 5000);
      waiting.push((data) => {
        clearTimeout(timer);
        resolve(data);
      });
    });
  });
  return new Promise((resolve, reject) => {
    socket.addEventListener('open', () => resolve(socket), { once: true });
    socket.addEventListener('error', () => reject(new Error('WebSocket connection failed.')), { once: true });
  });
}

after(() => {
  for (const socket of sockets) {
    if (socket.readyState === WebSocket.OPEN || socket.readyState === WebSocket.CONNECTING) socket.close();
  }
});

test('requires a secret to create rooms', async () => {
  const response = await fetch(new URL('/rooms', baseUrl), { method: 'POST' });
  assert.equal(response.status, 401);
  const incorrect = await fetch(new URL('/rooms', baseUrl), {
    method: 'POST',
    headers: { authorization: ['Bear', 'er ', 'y'.repeat(40)].join('') },
  });
  assert.equal(incorrect.status, 401);
});

test('pairs two players and forwards bounded binary messages', async () => {
  assert.ok(createToken && createToken.length >= 32, 'Set NETPLAY_RELAY_CREATE_TOKEN to the configured secret.');
  const created = await fetch(new URL('/rooms', baseUrl), {
    method: 'POST',
    headers: { authorization: ['Bear', 'er ', createToken].join('') },
  });
  assert.equal(created.status, 201);
  const { room, url } = await created.json();
  assert.match(room, /^[0-9a-f]{32}$/);

  const playerOne = await connect(url.replace(/^http/, 'ws'));
  assert.deepEqual(JSON.parse(await nextMessage(playerOne)), { type: 'waiting', player: 0, players: 1 });
  const playerTwo = await connect(url.replace(/^http/, 'ws'));
  assert.deepEqual(JSON.parse(await nextMessage(playerOne)), { type: 'paired', player: 0, players: 2 });
  assert.deepEqual(JSON.parse(await nextMessage(playerTwo)), { type: 'paired', player: 1, players: 2 });

  const bytes = Uint8Array.from([0, 1, 2, 127, 128, 255]);
  const received = nextMessage(playerOne);
  playerTwo.send(bytes);
  assert.deepEqual(new Uint8Array(await received), bytes);

  const third = new WebSocket(url.replace(/^http/, 'ws'));
  sockets.add(third);
  const result = await new Promise((resolve) => {
    third.addEventListener('open', () => resolve('open'), { once: true });
    third.addEventListener('error', () => resolve('rejected'), { once: true });
  });
  assert.equal(result, 'rejected');

  const peerLeft = nextMessage(playerOne);
  const closed = new Promise((resolve) => playerTwo.addEventListener('close', resolve, { once: true }));
  playerTwo.send(new Uint8Array(4097));
  assert.equal((await closed).code, 1009);
  assert.deepEqual(JSON.parse(await peerLeft), { type: 'peer-left' });
});
