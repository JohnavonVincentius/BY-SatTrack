// BY-SatTrack web control - zero-dependency Node.js server.
//
//   node server.js            (PORT=8080 HOST=0.0.0.0 by default)
//
//   GET  /                    dashboard (static/)
//   GET  /api/events          Server-Sent Events: "status" (2 Hz), "link" (sattrack up/down)
//   GET  /api/status          latest status JSON
//   POST /api/command         {"cmd":"target 180 45"} -> {"reply":{"type":"ok"}}
//
// Environment:
//   PORT, HOST                where the website listens
//   SATTRACK_HOST/PORT        where sattrack's UDP interface is (127.0.0.1:12345)
//   WEB_PASSWORD              if set, browsers must log in (HTTP basic auth, any user name)
'use strict';
const http = require('http');
const fs = require('fs');
const path = require('path');
const crypto = require('crypto');
const st = require('./lib/sattrack-udp');

const PORT = Number(process.env.PORT || 8080);
const HOST = process.env.HOST || '0.0.0.0';
const PASSWORD = process.env.WEB_PASSWORD || '';
const STATIC_DIR = path.join(__dirname, 'static');
const OFFLINE_AFTER_MS = 3000;

// Commands the website may send (first word)
const ALLOWED = new Set(['status', 'sensor', 'target', 'jog', 'az_zero', 'park', 'stop',
  'manual', 'track', 'help']);

const TYPES = {
  '.html': 'text/html; charset=utf-8', '.js': 'text/javascript; charset=utf-8',
  '.css': 'text/css; charset=utf-8', '.svg': 'image/svg+xml', '.ico': 'image/x-icon',
  '.png': 'image/png', '.json': 'application/json',
};

/* ---------- live status from sattrack ---------- */
let lastStatus = null;
let lastAt = 0;
let online = false;
const clients = new Set();

function broadcast(event, data) {
  const msg = `event: ${event}\ndata: ${JSON.stringify(data)}\n\n`;
  for (const res of clients) res.write(msg);
}

function setOnline(up) {
  if (up === online) return;
  online = up;
  broadcast('link', { online });
  console.log(`sattrack ${online ? 'connected' : 'not responding'} (${st.target.host}:${st.target.port})`);
}

st.subscribe();
st.on('status', (s) => {
  lastStatus = s;
  lastAt = Date.now();
  setOnline(true);
  broadcast('status', s);
});
st.on('error', (e) => console.error('udp:', e.message));
setInterval(() => { if (Date.now() - lastAt > OFFLINE_AFTER_MS) setOnline(false); }, 1000);
setInterval(() => { for (const res of clients) res.write(': keep-alive\n\n'); }, 15000);

/* ---------- http ---------- */
function json(res, code, obj) {
  res.writeHead(code, { 'Content-Type': 'application/json', 'Cache-Control': 'no-store' });
  res.end(JSON.stringify(obj));
}

function authorised(req) {
  if (!PASSWORD) return true;
  const m = /^Basic (.+)$/.exec(req.headers.authorization || '');
  if (!m) return false;
  const pass = Buffer.from(m[1], 'base64').toString().split(':').slice(1).join(':');
  const a = Buffer.from(pass), b = Buffer.from(PASSWORD);
  return a.length === b.length && crypto.timingSafeEqual(a, b);
}

function readBody(req, limit = 2048) {
  return new Promise((resolve, reject) => {
    let body = '', tooBig = false;
    req.on('data', (c) => {
      if (tooBig) return;                       // keep draining so a reply can be sent
      body += c;
      if (body.length > limit) { tooBig = true; body = ''; }
    });
    req.on('end', () => (tooBig ? reject(Object.assign(new Error('request too large'), { code: 413 })) : resolve(body)));
    req.on('error', reject);
  });
}

async function handleCommand(req, res) {
  let cmd;
  try {
    cmd = String(JSON.parse(await readBody(req)).cmd || '').trim();
  } catch (e) {
    return json(res, e.code === 413 ? 413 : 400, { error: e.code === 413 ? e.message : 'expected {"cmd":"..."}' });
  }
  const verb = cmd.split(/\s+/)[0].toLowerCase();
  if (!cmd || cmd.length > 200 || /[\r\n]/.test(cmd) || !ALLOWED.has(verb))
    return json(res, 400, { error: `command not allowed: "${cmd}"` });
  try {
    const reply = await st.send(cmd);
    json(res, 200, { reply });
  } catch (e) {
    json(res, 502, { error: e.message });
  }
}

function serveStatic(req, res) {
  const url = decodeURIComponent(new URL(req.url, 'http://x').pathname);
  const file = path.normalize(path.join(STATIC_DIR, url === '/' ? 'index.html' : url));
  if (!file.startsWith(STATIC_DIR + path.sep)) { res.writeHead(403); return res.end(); }
  fs.readFile(file, (err, data) => {
    if (err) { res.writeHead(404, { 'Content-Type': 'text/plain' }); return res.end('not found'); }
    res.writeHead(200, { 'Content-Type': TYPES[path.extname(file)] || 'application/octet-stream' });
    res.end(data);
  });
}

const server = http.createServer((req, res) => {
  if (!authorised(req)) {
    res.writeHead(401, { 'WWW-Authenticate': 'Basic realm="SatTrack"' });
    return res.end('login required');
  }
  const url = req.url.split('?')[0];

  if (req.method === 'GET' && url === '/api/events') {
    res.writeHead(200, {
      'Content-Type': 'text/event-stream', 'Cache-Control': 'no-store', Connection: 'keep-alive',
    });
    res.write(`event: link\ndata: ${JSON.stringify({ online })}\n\n`);
    if (lastStatus) res.write(`event: status\ndata: ${JSON.stringify(lastStatus)}\n\n`);
    clients.add(res);
    req.on('close', () => clients.delete(res));
    return;
  }
  if (req.method === 'GET' && url === '/api/status')
    return lastStatus ? json(res, 200, { online, status: lastStatus }) : json(res, 503, { online, error: 'no status yet' });
  if (req.method === 'POST' && url === '/api/command')
    return handleCommand(req, res);
  if (req.method === 'GET') return serveStatic(req, res);
  res.writeHead(405);
  res.end();
});

server.listen(PORT, HOST, () => {
  console.log(`SatTrack web control on http://${HOST}:${PORT}  ->  sattrack UDP ${st.target.host}:${st.target.port}` +
              (PASSWORD ? '  (password protected)' : ''));
});
