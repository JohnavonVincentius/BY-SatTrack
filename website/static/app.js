'use strict';
/* SatTrack web control - talks to server.js (/api/events, /api/command).
 * Status fields are sattrack's STATUS keys (app/include/udp.h). */

const $ = (id) => document.getElementById(id);
const fmt = (v, d = 1) => (typeof v === 'number' && isFinite(v) ? v.toFixed(d) : '–');
const sgn = (v, d = 1) => (typeof v === 'number' && isFinite(v) ? (v > 0 ? '+' : '') + v.toFixed(d) : '–');
let status = null;
let satTrail = [];         // recent satellite positions for the sky plot

/* ---------- sky plot geometry: centre = zenith, edge = horizon ---------- */
function polar(az, el) {
  const r = 100 * (90 - Math.max(0, Math.min(90, el))) / 90;
  const a = (az * Math.PI) / 180;
  return [r * Math.sin(a), -r * Math.cos(a)];
}
function place(el, az, elev) {
  const [x, y] = polar(az, elev);
  el.setAttribute('transform', `translate(${x.toFixed(2)} ${y.toFixed(2)})`);
}
(function drawTicks() {
  const g = $('ticks');
  for (let a = 0; a < 360; a += 10) {
    const r1 = a % 30 ? 96 : 92, t = (a * Math.PI) / 180;
    const l = document.createElementNS('http://www.w3.org/2000/svg', 'line');
    l.setAttribute('x1', r1 * Math.sin(t)); l.setAttribute('y1', -r1 * Math.cos(t));
    l.setAttribute('x2', 100 * Math.sin(t)); l.setAttribute('y2', -100 * Math.cos(t));
    g.appendChild(l);
  }
})();

$('plot').addEventListener('click', (ev) => {
  const svg = $('plot');
  const p = svg.createSVGPoint();
  p.x = ev.clientX; p.y = ev.clientY;
  const q = p.matrixTransform(svg.getScreenCTM().inverse());
  const r = Math.hypot(q.x, q.y);
  if (r > 100) return;
  const az = (Math.atan2(q.x, -q.y) * 180 / Math.PI + 360) % 360;
  $('gotoAz').value = az.toFixed(1);
  $('gotoEl').value = (90 - (r * 90) / 100).toFixed(1);
  $('gotoAz').focus();
});

/* ---------- log ---------- */
function log(text, isErr = false) {
  const li = document.createElement('li');
  if (isErr) li.className = 'err';
  const t = document.createElement('span');
  t.className = 'time';
  t.textContent = new Date().toLocaleTimeString();
  li.append(t, text);
  const ol = $('log');
  ol.prepend(li);
  while (ol.children.length > 100) ol.lastChild.remove();
}

/* ---------- commands ---------- */
async function send(cmd, btn) {
  if (btn) btn.disabled = true;
  try {
    const res = await fetch('/api/command', {
      method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ cmd }),
    });
    const body = await res.json();
    if (!res.ok) throw new Error(body.error || res.statusText);
    const r = body.reply;
    if (r.type === 'err') { log(`${cmd}: ${r.msg}`, true); return null; }
    log(`${cmd}: ok`);
    return r;
  } catch (e) {
    log(`${cmd}: ${e.message}`, true);
    return null;
  } finally {
    if (btn) btn.disabled = false;
  }
}

document.addEventListener('click', (ev) => {
  const b = ev.target.closest('button');
  if (b && b.dataset.cmd) send(b.dataset.cmd, b);
});

$('gotoForm').addEventListener('submit', (ev) => {
  ev.preventDefault();
  send(`target ${$('gotoAz').value} ${$('gotoEl').value}`, ev.submitter);
});
$('tleForm').addEventListener('submit', (ev) => {
  ev.preventDefault();
  const sat = $('tleSat').value.trim();
  const file = $('tleFile').value.trim();
  if (/\s/.test(sat) || /\s/.test(file))
    return log('track: use one word or the NORAD id (e.g. 33591 for NOAA 19), and a file name without spaces', true);
  satTrail = [];
  send(`track tle ${sat}${file ? ' ' + file : ''}`, ev.submitter);
});
$('zeroBtn').addEventListener('click', () => {
  if (confirm('Stop the dish and call its current azimuth 0°?')) send('az_zero', $('zeroBtn'));
});

/* ---------- manual jog: one step per press ---------- */
const jogStep = () => Number(document.querySelector('input[name=jogStep]:checked').value);
function jog(dir) { send(`jog ${dir[0] * jogStep()} ${dir[1] * jogStep()}`); }
for (const b of document.querySelectorAll('[data-jog]')) {
  const dir = b.dataset.jog.split(',').map(Number);
  b.addEventListener('click', () => jog(dir));
}
const JOG_KEYS = { ArrowUp: [0, 1], ArrowDown: [0, -1], ArrowLeft: [-1, 0], ArrowRight: [1, 0] };
document.addEventListener('keydown', (ev) => {
  if (!JOG_KEYS[ev.key] || ev.repeat || ev.target.matches('input, textarea, select')) return;
  ev.preventDefault();
  jog(JOG_KEYS[ev.key]);
});

/* ---------- rendering ---------- */
function setBadge(el, text, cls) {
  el.textContent = text;
  el.className = 'badge' + (cls ? ' ' + cls : '');
}
function dl(el, rows) {
  el.replaceChildren(...rows.flatMap(([k, v]) => {
    const dt = document.createElement('dt'), dd = document.createElement('dd');
    dt.textContent = k; dd.textContent = v;
    return [dt, dd];
  }));
}
function flag(text, cls) {
  const s = document.createElement('span');
  s.className = 'badge ' + cls;
  s.textContent = text;
  return s;
}
function countdown(unix) {
  let s = Math.round(unix - Date.now() / 1000);
  const sign = s < 0 ? '-' : '';
  s = Math.abs(s);
  const h = Math.floor(s / 3600), m = Math.floor((s % 3600) / 60), sec = s % 60;
  return `${sign}${h ? h + 'h ' : ''}${m}m ${String(sec).padStart(2, '0')}s`;
}

function render(s) {
  status = s;
  const sat = s.sat_name !== undefined;

  setBadge($('rotMode'), `rotator: ${s.mode}`, s.mode === 'hold' ? '' : 'good');
  setBadge($('trackMode'), `track: ${s.track}`, s.track === 'off' ? '' : 'good');
  $('gp').hidden = !s.gp_connected;
  if (s.gp_connected) setBadge($('gp'), 'GPredict connected', 'good');

  $('az').textContent = sgn(s.az, 1) + '°';
  $('el').textContent = fmt(s.el, 1) + '°';
  const auto = s.mode === 'auto';
  $('azTgt').textContent = auto ? `→ ${sgn(s.tgt_az, 1)}°` : '';
  $('elTgt').textContent = auto ? `→ ${fmt(s.tgt_el, 1)}°` : '';

  /* plot */
  place($('dishMark'), s.az, s.el);
  $('azNeedle').setAttribute('transform', `rotate(${s.az})`);
  $('tgtMark').hidden = !auto;
  if (auto) place($('tgtMark'), s.tgt_az, s.tgt_el);
  const satUp = sat && s.sat_el >= 0;
  $('satMark').hidden = !satUp;
  if (satUp) {
    place($('satMark'), s.sat_az, s.sat_el);
    const last = satTrail[satTrail.length - 1];
    if (!last || Math.abs(last[0] - s.sat_az) + Math.abs(last[1] - s.sat_el) > 0.3) satTrail.push([s.sat_az, s.sat_el]);
    if (satTrail.length > 600) satTrail.shift();
  }
  $('satPath').setAttribute('points', satTrail.map(([a, e]) => polar(a, e).map((v) => v.toFixed(1)).join(',')).join(' '));

  /* flags */
  const f = [];
  if (s.at_target) f.push(flag('on target', 'good'));
  if (s.el_fault) f.push(flag('EL pot not reading', 'bad'));
  if (s.el_limit) f.push(flag(`EL ${s.el_limit > 0 ? 'upper' : 'lower'} limit`, 'warn'));
  if (s.az_limit) f.push(flag(`AZ ${s.az_limit > 0 ? '+180°' : '−180°'} limit`, 'warn'));
  if (!s.az_enc_ok) f.push(flag('AZ encoder not working', 'warn'));
  if (s.track_error) f.push(flag(s.track_error, 'bad'));
  if (sat && s.sat_tle_age > 7) f.push(flag(`TLE ${s.sat_tle_age.toFixed(0)} days old`, 'warn'));
  $('flags').replaceChildren(...f);

  /* joystick */
  $('joyBtn').disabled = !s.joy_ok;
  $('joyState').textContent = !s.joy_ok ? 'no joystick found'
    : s.mode === 'manual' ? `stick x ${fmt(s.joy_x, 2)}  y ${fmt(s.joy_y, 2)}` : '';

  /* satellite */
  if (sat) {
    const rows = [
      ['Satellite', `${s.sat_name} (${s.sat_norad})`],
      ['Position', `Az ${fmt(s.sat_az)}°  El ${fmt(s.sat_el)}°  ${s.sat_visible ? '(visible)' : '(below horizon)'}`],
      ['Range', `${fmt(s.sat_range, 0)} km, ${fmt(s.sat_rate, 2)} km/s`],
    ];
    if (s.pass_aos !== undefined) {
      rows.push(s.sat_visible
        ? ['Pass', `max ${fmt(s.pass_max_el)}° at ${new Date(s.pass_tca * 1000).toLocaleTimeString()}, LOS in ${countdown(s.pass_los)}`]
        : ['Next pass', `AOS in ${countdown(s.pass_aos)} at az ${fmt(s.pass_aos_az)}°, max ${fmt(s.pass_max_el)}°`]);
    }
    dl($('satInfo'), rows);
  } else {
    dl($('satInfo'), s.track === 'gpredict' ? [['GPredict', `last target Az ${fmt(s.gp_az)}°  El ${fmt(s.gp_el)}°`]] : []);
  }

  dl($('sensors'), [
    ['AZ steps', `${s.az_steps} (${sgn(s.az_step_deg, 2)}°)`],
    ['AZ encoder', s.az_enc_ok ? `${s.az_count} (${sgn(s.az_count_deg, 2)}°)` : 'not working'],
    ['EL pot', `${fmt(s.el_volts, 4)} V (${fmt(s.el_deg, 2)}°)`],
    ['EL steps', String(s.el_steps)],
    ['Joystick', s.joy_ok ? `X ${fmt(s.joy_x_v, 3)} V  Y ${fmt(s.joy_y_v, 3)} V` : 'not found'],
  ]);
  dl($('details'), [
    ['AZ speed', `${fmt(s.az_speed, 2)} °/s`], ['EL speed', `${fmt(s.el_speed, 2)} °/s`],
    ['Board time', new Date(s.time * 1000).toLocaleTimeString()],
    ['Ground station', `${fmt(s.gs_lat, 5)}, ${fmt(s.gs_lon, 5)}, ${fmt(s.gs_alt, 0)} m (${s.gs_src === 'gps' ? 'GPS' : 'ProjConf.h'})`],
    ['GPS', { none: 'not connected', nodata: 'no data', nofix: `no fix (${s.gps_sats} sats)`, fix: `fix, ${s.gps_sats} sats` }[s.gps] || '–'],
    ['Clock vs GPS', s.gps_clock_err === undefined ? '–' : `${sgn(s.gps_clock_err, 2)} s`],
  ]);
}

/* ---------- live updates ---------- */
function connect() {
  const es = new EventSource('/api/events');
  es.addEventListener('status', (ev) => render(JSON.parse(ev.data)));
  es.addEventListener('link', (ev) => {
    const { online } = JSON.parse(ev.data);
    setBadge($('link'), online ? 'online' : 'sattrack not responding', online ? 'good' : 'bad');
  });
  es.onerror = () => setBadge($('link'), 'website offline', 'bad');
}
connect();
setInterval(() => { if (status) render(status); }, 1000);   // keep countdowns ticking
