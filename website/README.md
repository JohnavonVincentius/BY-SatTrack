# SatTrack web control

A small Node.js website that controls the rotator through `sattrack`'s UDP
interface (`app/include/udp.h`). It needs Node.js 16 or newer and has no npm
dependencies, so there is nothing to install.

```
browser  --HTTP/SSE-->  website/server.js  --UDP 127.0.0.1:12345-->  sattrack
```

## Run

On the board, with `sattrack` running:

```sh
cd website
node server.js                     # http://<board-ip>:8080
WEB_PASSWORD=secret node server.js # ask browsers for a password (any user name)
```

| Variable | Default | |
|---|---|---|
| `PORT`, `HOST` | `8080`, `0.0.0.0` | where the website listens |
| `SATTRACK_HOST`, `SATTRACK_PORT` | `127.0.0.1`, `12345` | sattrack's UDP interface |
| `WEB_PASSWORD` | unset | if set, HTTP basic auth is required |

Anyone who can open the page can move the dish. Set `WEB_PASSWORD` on any
network you don't fully trust.

To run it as a service next to `sattrack`, see `../deploy/sattrack-web.service`.

## Page

* **Sky plot:** the centre is the zenith and the edge is the horizon. It shows
  the dish (blue), its target (amber) and the tracked satellite with its recent
  path (green). Click the plot to fill in a target.
* **Go to / Stop / Park**
* **Manual:** each press of an arrow button (or arrow key) moves the target
  by the chosen step (`jog`). "Use joystick" hands control to the physical
  joystick. AZ turns -180° to +180° from its zero mark.
* **Tracking:** follow GPredict, or track a satellite onboard from a TLE file
  (name as one word or NORAD id), with the next-pass countdown.
* **Sensors:** raw AZ steps, encoder count, EL pot volts and joystick volts,
  for working out the calibration values in `app/src/ProjConf.h`, and
  "Set AZ zero here" (`az_zero`).
* **Details and a command log.**

## HTTP API (used by the page)

| | |
|---|---|
| `GET /api/events` | Server-Sent Events: `status` (2 Hz, sattrack's STATUS keys as an object), `link` (`{"online":bool}`) |
| `GET /api/status` | latest status |
| `POST /api/command` | `{"cmd":"target 180 45"}` returns `{"reply":{"type":"ok"}}` (sattrack's text reply as an object) |

sattrack itself replies in plain text (`app/include/udp.h`); `lib/sattrack-udp.js`
turns each reply into an object (`type`, `msg`, and one field per `key=value`
line, numbers converted). Only the sattrack commands the page uses are
accepted: `status`, `sensor`, `target`, `jog`, `az_zero`, `park`, `stop`,
`manual`, `track`, `help`.

`lib/sattrack-udp.js` is the UDP client on its own. Try it with
`node lib/sattrack-udp.js sensor`.
