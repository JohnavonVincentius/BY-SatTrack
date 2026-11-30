// sattrack-udp.js - Node.js client for the sattrack UDP interface
// (protocol: app/include/udp.h). No dependencies.
//
//   const st = require('./lib/sattrack-udp');
//   st.subscribe();                                  // 'status' events at 2 Hz
//   st.on('status', s => console.log(s.az, s.el));
//   const reply = await st.send('target 180 45');    // { type: 'ok' }
//
// sattrack replies in plain text: a first line (OK / ERR <msg> / STATUS /
// SENSOR / HELP) and key=value lines. parse() turns that into an object:
//   "ERR bad thing"          -> { type: 'err', msg: 'bad thing' }
//   "STATUS\naz=12.5\n..."   -> { type: 'status', az: 12.5, ... }  (numbers converted)
//   "HELP\n..."              -> { type: 'help', lines: [...] }
//
// Each request uses its own socket, so a late reply can never be mistaken
// for the answer to a different request.
//
// Run directly for a quick test:  node lib/sattrack-udp.js [command ...]
'use strict';
const dgram = require('dgram');
const { EventEmitter } = require('events');

const HOST = process.env.SATTRACK_HOST || '192.168.7.2';
const PORT = Number(process.env.SATTRACK_PORT || 12345);
const SUBSCRIBE_EVERY_MS = 10000;   // must be < UDP_SUB_TIMEOUT_S (30 s)

const events = new EventEmitter();
const NUMBER = /^[-+]?(\d+\.?\d*|\.\d+)(e[-+]?\d+)?$/i;

function parse(text) {
  const lines = text.replace(/\n$/, '').split('\n');
  const first = lines.shift() || '';
  const sp = first.indexOf(' ');
  const out = { type: (sp < 0 ? first : first.slice(0, sp)).toLowerCase() };
  if (sp >= 0) out.msg = first.slice(sp + 1);
  if (out.type === 'help') { out.lines = lines; return out; }
  for (const l of lines) {
    const eq = l.indexOf('=');
    if (eq < 1 || l.startsWith('#')) continue;
    const k = l.slice(0, eq), v = l.slice(eq + 1);
    out[k] = NUMBER.test(v) ? Number(v) : v;
  }
  return out;
}

// Send one command; resolves with the parsed reply.
function send(cmd, timeoutMs = 1500) {
  return new Promise((resolve, reject) => {
    const sock = dgram.createSocket('udp4');
    let done = false;
    const finish = (err, msg) => {
      if (done) return;
      done = true;
      clearTimeout(timer);
      sock.close();
      if (err) reject(err); else resolve(msg);
    };
    const timer = setTimeout(
      () => finish(new Error(`sattrack did not reply to "${cmd}" - is it running?`)), timeoutMs);
    sock.on('message', (buf) => finish(null, parse(buf.toString())));
    sock.on('error', (e) => finish(e));
    sock.send(cmd, PORT, HOST, (e) => { if (e) finish(e); });
  });
}

// Keep a status subscription alive on a long-lived socket.
let subSock = null;
function subscribe() {
  if (subSock) return;
  subSock = dgram.createSocket('udp4');
  subSock.on('message', (buf) => {
    const msg = parse(buf.toString());
    if (msg.type === 'status') events.emit('status', msg);
  });
  subSock.on('error', (e) => events.emit('error', e));
  const renew = () => subSock.send('subscribe', PORT, HOST, () => {});
  subSock.bind(0, renew);
  setInterval(renew, SUBSCRIBE_EVERY_MS).unref();
}

module.exports = {
  send,
  parse,
  subscribe,
  on: events.on.bind(events),
  target: { host: HOST, port: PORT },
};

if (require.main === module) {
  const cmd = process.argv.slice(2).join(' ') || 'status';
  send(cmd, 4000)
    .then((r) => console.log(r))
    .catch((e) => { console.error(e.message); process.exit(1); });
}
