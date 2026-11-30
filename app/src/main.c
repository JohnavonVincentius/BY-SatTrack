/*
 * sattrack - BeagleY-AI satellite tracker.
 *
 * Threads:
 *   rotator  50 Hz AZ / EL sensor + motor control      (rotator.c)
 *   track    GPredict (rotctld) or onboard SGP4 targets (track.c, sat/)
 *   udp      status / control for the Node.js web server (udp.c)
 *   main     start-up, LCD + console status, shutdown  (this file)
 *
 * Usage:   sudo ./sattrack [manual | hold | gpredict | tle <sat> [tle-file]]
 *            manual   joystick control (default)
 *            hold     hold position, wait for UDP / GPredict commands
 *            gpredict follow GPredict on TCP 4533
 *            tle      track <sat> (name or NORAD id) from TRACK_TLE_FILE
 *          sudo only for real-time priority of the step threads.
 *          Leave the joystick centred at start-up. Ctrl+C brakes and stops.
 *
 * Console: type any UDP command (udp.h) and press Enter, e.g. "sensor",
 * "jog 5 0", "az_zero", "target 180 45". "quiet" toggles the status line.
 */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/select.h>
#include <time.h>
#include <unistd.h>

#include "ProjConf.h"
#include <hal/lcd.h>

#include "cmd.h"
#include "rotator.h"
#include "track.h"
#include "udp.h"

#define STATUS_HZ 5

static volatile sig_atomic_t running = 1;
static void on_signal(int s) { (void)s; running = 0; }

static void usage(const char *prog) {
  fprintf(stderr, "usage: %s [manual | hold | gpredict | tle <sat> [tle-file]]\n", prog);
}

/* 3-letter mode tag for the LCD */
static const char *mode_tag(const struct rot_status *r, const struct track_status *t) {
  if (t->mode == TRACK_GPREDICT) return "GPR";
  if (t->mode == TRACK_TLE)      return "TLE";
  switch (r->mode) {
  case ROT_MANUAL: return "MAN";
  case ROT_AUTO:   return "TGT";
  default:         return "HLD";
  }
}

static int quiet;   // console status line off

static void console_command(char *line) {
  line[strcspn(line, "\r\n")] = '\0';
  char *p = line;
  while (*p == ' ' || *p == '\t') p++;
  if (!*p) return;
  if (!strcmp(p, "quiet")) {
    quiet = !quiet;
    printf("\nstatus line %s\n", quiet ? "off" : "on");
    return;
  }
  static char reply[4096];
  cmd_execute(p, reply, sizeof reply);
  printf("\n%s", reply);
  fflush(stdout);
}

static void show_status(int lcd_ok) {
  struct rot_status r;
  struct track_status t;
  rotator_getStatus(&r);
  track_getStatus(&t);

  const char *flag = r.el_fault ? " POT?" : r.el_limit ? " EL-LIM" : r.az_limit ? " AZ-WRAP" : "";
  if (!quiet) printf("\r[%-6s|%-8s] AZ %+7.2f (enc %+7.2f) EL %6.2f (%5.3fV) -> "
         "AZ %+7.2f EL %6.2f | %+6.2f %+6.2f deg/s%s%s%-8s",
         rotator_modeName(r.mode), track_modeName(t.mode), r.az, r.az_enc_deg,
         r.el, r.el_volts, r.tgt_az, r.tgt_el, r.az_speed, r.el_speed,
         r.at_target ? " OK" : "", t.gp_connected ? " GP" : "", flag);
  fflush(stdout);

  if (lcd_ok) {
    char line[32];
    snprintf(line, sizeof line, "AZ%6.1f EL%5.1f", r.az, r.el);
    lcd_setLine(0, line);
    if (t.mode == TRACK_TLE && t.sat_loaded && !t.visible && t.pass_valid) {
      long s = (long)(t.aos_unix - (double)time(NULL));   // countdown to AOS
      if (s < 0) s = 0;
      snprintf(line, sizeof line, "TLE AOS %02ld:%02ld:%02ld", s / 3600, s / 60 % 60, s % 60);
    } else {
      snprintf(line, sizeof line, "%.3s%7.1f%5.1f%s", mode_tag(&r, &t), r.tgt_az, r.tgt_el,
               r.el_fault ? "!" : r.at_target ? "*" : "");
    }
    lcd_setLine(1, line);
  }
}

int main(int argc, char **argv) {
  /* ---- arguments ---- */
  enum rot_mode start_rot = ROT_MANUAL;
  enum track_mode start_track = TRACK_OFF;
  const char *sat = NULL, *tle_file = NULL;
  if (argc >= 2) {
    if (!strcmp(argv[1], "manual"))        start_rot = ROT_MANUAL;
    else if (!strcmp(argv[1], "hold"))     start_rot = ROT_HOLD;
    else if (!strcmp(argv[1], "gpredict")) start_track = TRACK_GPREDICT;
    else if (!strcmp(argv[1], "tle") && argc >= 3) {
      start_track = TRACK_TLE;
      sat = argv[2];
      tle_file = argc >= 4 ? argv[3] : NULL;
    } else { usage(argv[0]); return 2; }
  }

  struct sigaction sa = { .sa_handler = on_signal };
  sigemptyset(&sa.sa_mask);
  sigaction(SIGINT, &sa, NULL);
  sigaction(SIGTERM, &sa, NULL);
  signal(SIGPIPE, SIG_IGN);      // GPredict / clients closing sockets mustn't kill us

  quiet = !isatty(STDOUT_FILENO);         // no live status line under systemd / in a log

  /* ---- start-up ---- */
  int lcd_ok = lcd_init(LCD_I2CBUS, LCD_I2C_ADDR) == 0;
  if (lcd_ok) { lcd_setLine(0, "SatTrack"); lcd_setLine(1, "Starting..."); }
  else fprintf(stderr, "LCD not found on %s @0x%02x - console only\n", LCD_I2CBUS, LCD_I2C_ADDR);

  if (rotator_init() < 0) {
    fprintf(stderr, "rotator init failed\n");
    if (lcd_ok) { lcd_setLine(1, "Rotator FAIL"); lcd_cleanup(); }
    return 1;
  }
  rotator_setMode(start_rot);
  if (rotator_start() < 0) { fprintf(stderr, "rotator thread failed\n"); rotator_shutdown(); return 1; }

  track_init();
  if (track_start() < 0) fprintf(stderr, "track thread failed\n");
  if (start_track == TRACK_GPREDICT) track_setMode(TRACK_GPREDICT);
  if (start_track == TRACK_TLE && track_setSatellite(sat, tle_file) < 0) {
    struct track_status t;
    track_getStatus(&t);
    fprintf(stderr, "track: %s - holding\n", t.error);
    rotator_hold();
  }

  int udp_ok = udp_init() == 0 && udp_start() == 0;
  if (!udp_ok) fprintf(stderr, "UDP control on %s:%d unavailable\n", UDP_BIND_ADDR, UDP_PORT);

  printf("SatTrack running: rotctld TCP %d, UDP %s:%d%s. Ctrl+C to stop.\n"
         "Type a command + Enter (help, sensor, jog 5 0, az_zero, ...; quiet = no status line)\n\n",
         TRACK_ROTCTLD_PORT, UDP_BIND_ADDR, UDP_PORT, udp_ok ? "" : " (off)");

  /* ---- main loop: status display + console commands ---- */
  char in[256];
  int in_len = 0, stdin_ok = 1;
  while (running) {
    show_status(lcd_ok);

    fd_set rf;
    FD_ZERO(&rf);
    if (stdin_ok) FD_SET(STDIN_FILENO, &rf);
    struct timeval tv = { 0, 1000000 / STATUS_HZ };   // EINTR on Ctrl+C just ends it sooner
    if (select(stdin_ok ? STDIN_FILENO + 1 : 0, &rf, NULL, NULL, &tv) > 0 && FD_ISSET(STDIN_FILENO, &rf)) {
      ssize_t n = read(STDIN_FILENO, in + in_len, sizeof in - 1 - (size_t)in_len);
      if (n <= 0) { stdin_ok = 0; continue; }       // no console (EOF): status only
      in_len += (int)n;
      in[in_len] = '\0';
      char *nl;
      while ((nl = strchr(in, '\n'))) {
        *nl = '\0';
        console_command(in);
        in_len -= (int)(nl + 1 - in);
        memmove(in, nl + 1, (size_t)in_len + 1);
      }
      if (in_len >= (int)sizeof in - 1) in_len = 0;  // over-long line: drop it
    }
  }

  /* ---- shutdown (reverse order) ---- */
  printf("\nStopping...\n");
  if (lcd_ok) { lcd_setLine(0, "SatTrack"); lcd_setLine(1, "Stopping..."); }
  udp_shutdown();
  track_shutdown();
  rotator_shutdown();            // brakes to rest, then disables the drivers

  if (lcd_ok) {
    lcd_setLine(1, "Stopped");
    lcd_cleanup();
  }
  printf("Stopped.\n");
  return 0;
}
