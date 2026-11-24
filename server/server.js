// obsMix Video Call server: serves the guest page and relays WebRTC signaling between obsMix
// (the host of a room) and its guests. Media never passes through here: it goes peer to peer (or
// through TURN). Small on purpose: rooms live in memory only.
//
//   GET  /call/<room>                 the guest page
//   GET  /static/<file>               its script / style
//   WS   /ws                          guests' signaling (JSON messages, see below)
//   GET  /host/events?room=&key=      obsMix: the room's messages (Server-Sent Events)
//   POST /host/send {room, key, messages: [...]}   obsMix: messages to guests, in order
//
// ICE servers: STUN_URLS (default Google's STUN) and, with TURN_SECRET, TURN_URLS with
// short-lived credentials (coturn "use-auth-secret": user = "<expiry>:<room>", password =
// base64(HMAC-SHA1(secret, user))), sent to obsMix ('hosting') and to each guest ('welcome').
// Nobody can use the TURN server without a link to a room that is open.
//
// ACCESS_KEY: only an obsMix that sends it (header X-Access-Key) can open rooms, and guests only
// join rooms an obsMix has opened. Without it the server is open to anyone who finds it: set it on
// any server reachable from the internet (the server says so when it starts).
//
// Messages
//   host  -> opens (or takes back) a room with its key (the first key that opens it owns it)
//   guest -> {type:'guest', room, name}              a guest joins; gets {type:'welcome', id}
//   host  <- {type:'guest-joined', id, name} / {type:'guest-left', id}
//   guest <- {type:'host-left'} / {type:'host-here'}
//   both  -> {type:'signal', to?, data}  relayed as {type:'signal', from, data} (a guest's goes to
//            the host; the host's to guest `to`)

import { createServer } from 'node:http';
import { readFile } from 'node:fs/promises';
import { createHmac, randomBytes, timingSafeEqual } from 'node:crypto';
import { extname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { WebSocketServer } from 'ws';

const PORT = Number(process.env.PORT || 8090);
const HOST = process.env.HOST || '0.0.0.0';
const PUBLIC = join(fileURLToPath(new URL('.', import.meta.url)), 'public');
const ROOM_RE = /^[A-Za-z0-9_-]{4,64}$/;
const MAX_GUESTS = 16;
const MAX_MESSAGE = 64 * 1024;
const list = (v) => (v || '').split(',').map((s) => s.trim()).filter(Boolean);
const STUN_URLS = list(process.env.STUN_URLS || 'stun:stun.l.google.com:19302');
const TURN_URLS = list(process.env.TURN_URLS);
const TURN_SECRET = process.env.TURN_SECRET || '';
const TURN_TTL = Number(process.env.TURN_TTL || 12 * 3600); // seconds
const ACCESS_KEY = process.env.ACCESS_KEY || '';

function accessGranted(req) {
  if (!ACCESS_KEY) return true;
  const given = Buffer.from(String(req.headers['x-access-key'] || ''));
  const wanted = Buffer.from(ACCESS_KEY);
  return given.length === wanted.length && timingSafeEqual(given, wanted);
}

function iceServers(room) {
  const servers = STUN_URLS.length ? [{ urls: STUN_URLS }] : [];
  if (TURN_SECRET && TURN_URLS.length) {
    const username = `${Math.floor(Date.now() / 1000) + TURN_TTL}:${room}`;
    const credential = createHmac('sha1', TURN_SECRET).update(username).digest('base64');
    servers.push({ urls: TURN_URLS, username, credential });
  }
  return servers;
}

const types = { '.html': 'text/html; charset=utf-8', '.js': 'text/javascript; charset=utf-8', '.css': 'text/css; charset=utf-8' };

async function sendFile(res, file) {
  try {
    const body = await readFile(join(PUBLIC, file));
    res.writeHead(200, { 'Content-Type': types[extname(file)] || 'application/octet-stream', 'Cache-Control': 'no-cache' });
    res.end(body);
  } catch {
    res.writeHead(404).end('not found');
  }
}

const http = createServer((req, res) => {
  const url = new URL(req.url, 'http://x');
  const path = url.pathname;
  if (path === '/host/events' && req.method === 'GET') return hostEvents(req, res, url.searchParams);
  if (path === '/host/send' && req.method === 'POST') return hostSend(req, res);
  if (/^\/call\/[A-Za-z0-9_-]+\/?$/.test(path)) return sendFile(res, 'guest.html');
  const asset = path.match(/^\/static\/([a-z0-9-]+\.(js|css))$/);
  if (asset) return sendFile(res, asset[1]);
  if (path === '/health') return res.writeHead(200).end('ok');
  res.writeHead(404).end('not found');
});

// room -> { key, host: ws|null, guests: Map<id, {ws, name}> }
const rooms = new Map();

function send(ws, message) {
  if (ws && ws.readyState === ws.OPEN) ws.send(JSON.stringify(message));
}

function roomOf(id) {
  let room = rooms.get(id);
  if (!room) {
    room = { key: null, host: null, guests: new Map() };
    rooms.set(id, room);
  }
  return room;
}

function dropIfEmpty(id) {
  const room = rooms.get(id);
  if (room && !room.host && room.guests.size === 0) rooms.delete(id);
}

const wss = new WebSocketServer({ server: http, path: '/ws', maxPayload: MAX_MESSAGE });

wss.on('connection', (ws) => {
  ws.alive = true;
  ws.on('pong', () => { ws.alive = true; });

  ws.on('message', (raw) => {
    let m;
    try { m = JSON.parse(raw); } catch { return; }
    if (!m || typeof m.type !== 'string') return;

    if (m.type === 'guest') {
      if (ws.role || !ROOM_RE.test(m.room || '')) return ws.close();
      // Only rooms an obsMix opened (so nobody gets TURN credentials without one).
      if (!rooms.get(m.room)?.key) { send(ws, { type: 'error', error: 'room closed' }); return ws.close(); }
      const room = roomOf(m.room);
      if (room.guests.size >= MAX_GUESTS) { send(ws, { type: 'error', error: 'room full' }); return ws.close(); }
      const id = randomBytes(4).toString('hex');
      const name = String(m.name || 'Guest').slice(0, 40);
      room.guests.set(id, { ws, name });
      ws.role = 'guest';
      ws.room = m.room;
      ws.id = id;
      send(ws, { type: 'welcome', id, host: !!room.host, iceServers: iceServers(m.room) });
      if (room.host) room.host.send({ type: 'guest-joined', id, name });
      return;
    }

    if (m.type === 'signal' && ws.role === 'guest') {
      const room = rooms.get(ws.room);
      if (room && room.host) room.host.send({ type: 'signal', from: ws.id, data: m.data });
    }
  });

  ws.on('close', () => {
    if (process.env.DEBUG) console.log(new Date().toISOString(), 'ws close', ws.role, ws.id || '');
    const room = rooms.get(ws.room);
    if (!room || ws.role !== 'guest') return;
    room.guests.delete(ws.id);
    if (room.host) room.host.send({ type: 'guest-left', id: ws.id });
    dropIfEmpty(ws.room);
  });
});

// --- obsMix (the host of a room): Server-Sent Events in, POSTs out ------------------------------

function hostAllowed(roomId, key) {
  if (!ROOM_RE.test(roomId || '') || typeof key !== 'string' || key.length < 8) return null;
  const room = roomOf(roomId);
  if (room.key && room.key !== key) return null;
  room.key = key;
  return room;
}

function hostEvents(req, res, params) {
  if (!accessGranted(req)) return res.writeHead(401).end('wrong access key');
  const roomId = params.get('room');
  const room = hostAllowed(roomId, params.get('key'));
  if (!room) return res.writeHead(403).end('room taken');
  res.writeHead(200, {
    'Content-Type': 'text/event-stream',
    'Cache-Control': 'no-cache',
    'Connection': 'keep-alive',
    'X-Accel-Buffering': 'no', // behind nginx: no buffering
  });
  res.write(':ok\n\n');
  const host = {
    send: (m) => res.write(`data: ${JSON.stringify(m)}\n\n`),
    close: () => res.end(),
  };
  if (room.host) room.host.close(); // obsMix reconnected: the new connection takes over
  room.host = host;
  host.send({ type: 'hosting', room: roomId, iceServers: iceServers(roomId) });
  for (const [id, g] of room.guests) {
    host.send({ type: 'guest-joined', id, name: g.name });
    send(g.ws, { type: 'host-here' });
  }
  const keepAlive = setInterval(() => res.write(':\n\n'), 15000); // obsMix drops a silent stream
  req.on('close', () => {
    clearInterval(keepAlive);
    if (room.host !== host) return;
    room.host = null;
    for (const g of room.guests.values()) send(g.ws, { type: 'host-left' });
    dropIfEmpty(roomId);
  });
}

function hostSend(req, res) {
  if (!accessGranted(req)) return res.writeHead(401).end();
  let body = '';
  req.on('data', (chunk) => {
    body += chunk;
    if (body.length > MAX_MESSAGE * 4) req.destroy();
  });
  req.on('end', () => {
    let m;
    try { m = JSON.parse(body); } catch { return res.writeHead(400).end(); }
    const room = rooms.get(m.room);
    if (!room || room.key !== m.key || !Array.isArray(m.messages)) return res.writeHead(403).end();
    for (const msg of m.messages) {
      if (msg && msg.type === 'signal') {
        const g = room.guests.get(msg.to);
        if (g) send(g.ws, { type: 'signal', from: 'host', data: msg.data });
      }
    }
    res.writeHead(204).end();
  });
}

// Dead connections (a laptop lid closed) go away within a minute.
setInterval(() => {
  for (const ws of wss.clients) {
    if (!ws.alive) { ws.terminate(); continue; }
    ws.alive = false;
    ws.ping();
  }
}, 30000);

http.listen(PORT, HOST, () => {
  console.log(`obsMix call server on http://${HOST}:${PORT} (TURN ${TURN_SECRET && TURN_URLS.length ? TURN_URLS.join(' ') : 'off'})`);
  if (!ACCESS_KEY) console.log('WARNING: no ACCESS_KEY: anyone who finds this server can use it. Set ACCESS_KEY and type the same key in obsMix (Add Input > Video Call).');
});
