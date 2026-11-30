# ENSC 351
Group Project
## SAT-Tracker
Rotation Control (azimuth)
- stepper motor
- rotary encoder
- Wolfrom gearbox

Elevation Control (elevation)
- stepper motor
- potentiometer

Pulse Generation
- PWM signal

## Software layout

```
app/src/main.c        start-up, LCD + console status, shutdown
app/src/rotator.c     50 Hz control thread: AZ axis (stepper + encoder,
                      -180..+180), EL axis (pot + stepper, soft limits), ADC,
                      joystick, drivers
app/src/motion.c      shared accel / braking / position profile
app/src/track.c       tracking thread: GPredict (rotctld) or onboard SGP4
app/src/cmd.c         text commands (console + UDP) and their replies
app/src/udp.c         UDP control/status for the Node.js web server
app/src/ProjConf.h    wiring, calibration and tuning (shared with the tests)
sat/                  SGP4, TLE, look angles, rotctld server (no HAL)
hal/                  board drivers (stepper, eQEP, ADC, LCD, GPIO, UART, GPS, ...)
website/              Node.js web control (see website/README.md)
app/test/, sat_test/  hardware and tracking test programs
```

Headers for `app/` are in `app/include/`. The sensor drivers the rotator uses
are `<hal/azimuth.h>` (encoder) and `<hal/elevation.h>` (pot).

## Build and run

```sh
mkdir -p build && cd build && cmake .. && make      # cmake -DDEPLOY=OFF .. to skip scp
```

On the board (`sudo` gives the step threads real-time priority):

```sh
sudo ./sattrack                 # joystick control (default)
sudo ./sattrack hold            # hold, wait for UDP / GPredict
sudo ./sattrack gpredict        # follow GPredict, TCP 4533
sudo ./sattrack tle ISS         # onboard SGP4 from amateur.txt (tle/fetch_tle.sh)
sudo ./sattrack tle 25544 stations.txt
```

### GPredict

`sattrack` is a Hamlib `rotctld` rotator on TCP 4533 (always listening, up
to 4 clients at once).

1. On the board: `sudo ./sattrack gpredict`, or type `track gpredict` into a
   running sattrack. **GPredict's targets are only followed in this mode**; in
   any other mode they are acknowledged but ignored (`status` shows them as
   `gp_az` / `gp_el`, and `gp_connected=1`).
2. GPredict: *Edit > Preferences > Interfaces > Rotators > Add*: host = board
   IP, port = 4533, **Az type = 0 -> 360** (matches `TRACK_GPREDICT_AZ_180 0`
   in ProjConf.h), El 0 -> 90. The rotator turns the targets into its own
   -180..+180 range.
3. In a module: *menu > Antenna Control*, pick the satellite and the rotator,
   then **Track** and **Engage**.

GPredict 2.2.x / 2.3 on Windows sends its commands without a newline; the
server takes a command as complete after 20 ms of quiet, so those work too.

**Disengage GPredict before stopping or restarting sattrack.** GPredict
doesn't handle its rotator connection closing (it doesn't ignore SIGPIPE),
so it quits on its next command if sattrack goes away under it. sattrack
itself never closes a GPredict connection.

The board's clock (or the GPS) doesn't matter here, GPredict does the orbit
maths on the PC, so the PC's clock and ground-station location must be right.
The board clock must be right for onboard tracking (`timedatectl`).

## Calibration

All calibration values are in `app/src/ProjConf.h` (CALIBRATION section).
Work them out from the raw readings, then rebuild. Type these into the
`sattrack` console (or send them over UDP):

```
sensor          # raw readings: AZ steps + encoder count, EL pot volts, joystick
jog 10 0        # move the target 10 deg in AZ (jog <daz> <del>)
target 90 45    # go to az/el
az_zero         # brake, then call the current azimuth 0 (steps + encoder = 0)
```

* **AZ:** put the dish on its zero mark and `az_zero`. Turn it to a known
  angle (joystick or `jog`), read `sensor`, and set `AZ_DEG_PER_STEP` =
  angle / `az_steps` (or fix `AZ_GEAR_RATIO`), and the encoder from
  angle / `az_count` (`AZ_ENC_PPR`, `AZ_ENC_DIR`).
* **EL:** `el_volts` with the dish level -> `EL_CAL_V0`, pointing straight
  up -> `EL_CAL_V90`.

## Azimuth range and zero

AZ is the rotator angle from its zero mark, **-180 to +180 deg**. It can't
pass 180, so a target is reached whichever way stays inside the range: from
+170, `target 190 0` (= -170) goes the long way round through 0. `180` is
reached at whichever end is nearer.

The zero is "step count = encoder count = 0". There is no save file:

* **Program / service restart:** the eQEP hardware keeps counting while
  sattrack is down, so AZ is picked up from the encoder count.
* **Board reset / power cycle:** the count is lost and AZ starts at 0, so put
  the dish on its zero mark (or `az_zero` once it's there).
* `stepgen_test` re-zeroes the eQEP; `az_zero` again after using it.

To run sattrack as a service, see `deploy/sattrack.service`.

## GPS

A GPS module on the HAT UART (`/dev/ttyAMA0`, `UART0_DEV` in `hal/devconf.h`;
GPS TX -> board RX on HAT pin 10) is read by `hal/gps` (NMEA `GGA` + `RMC`, any
talker: GP, GN, BD, ...). The tracking thread polls it:

* **Location:** with a fix of `GPS_MIN_SATS`+ satellites the ground station is
  set from the GPS (lat, lon, ellipsoid height); until then `OBS_*` in
  ProjConf.h is used. It is re-applied only if the fix moves > `GPS_MOVE_M`.
* **Time:** every `GPS_CLOCK_CHECK_S`, if the board clock is off by more than
  `GPS_CLOCK_MAX_ERR_S` it is set from GPS (needs root, as the service runs).
  GPS time is only trusted once `RMC` reports a valid fix.

`status` shows `gs_*` (location in use and its source), `gps`
(`none|nodata|nofix|fix`), `gps_sats` and `gps_clock_err`. To check the
module on its own: `./gps_test` (decoded) or `./gps_test raw` (NMEA too).
The UART must be enabled and not used as a serial console.

## Web server (UDP)

`sattrack` listens on UDP `127.0.0.1:12345` (`UDP_BIND_ADDR` / `UDP_PORT` in
ProjConf.h). Each datagram is one text command, the same as in the console:
`status`, `sensor`, `subscribe`, `target <az> <el>`, `jog <daz> <del>`,
`az_zero`, `park`, `stop`, `manual`, `track gpredict|off`,
`track tle <sat> [file]` and `help`. Replies are plain text: a first line
(`OK`, `ERR <message>`, `STATUS`, `SENSOR`, `HELP`) then `key=value` lines.
The full protocol and status keys are documented in `app/include/udp.h`.

The website in `website/` uses this interface. On the board, with `sattrack` running:

```sh
cd website && node server.js        # then open http://<board-ip>:8080
```

See `website/README.md` for options (port, password) and `deploy/sattrack-web.service`.
