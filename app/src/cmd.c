#define _POSIX_C_SOURCE 200809L

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "ProjConf.h"
#include "cmd.h"
#include "rotator.h"
#include "track.h"

/* ---------- reply text: first line = type, then key=value lines ---------- */
struct out { char *p; int len, used; };

static void put(struct out *o, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void put(struct out *o, const char *fmt, ...) {
  if (o->used >= o->len - 1) return;
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(o->p + o->used, (size_t)(o->len - o->used), fmt, ap);
  va_end(ap);
  if (n > 0) o->used += n;
  if (o->used > o->len - 1) o->used = o->len - 1;
}

/* key=text, with any line breaks in the text turned into spaces */
static void put_str(struct out *o, const char *key, const char *s) {
  put(o, "%s=", key);
  for (; *s; s++) put(o, "%c", (*s == '\n' || *s == '\r') ? ' ' : *s);
  put(o, "\n");
}

static int reply_ok(char *reply, int len) { return snprintf(reply, (size_t)len, "OK\n"); }

static int reply_err(char *reply, int len, const char *msg) {
  return snprintf(reply, (size_t)len, "ERR %s\n", msg);
}

static int parse_double(const char *s, double *out) {
  if (!s) return -1;
  char *end;
  *out = strtod(s, &end);
  return (end == s || *end) ? -1 : 0;
}

static double unix_s(void) {
  struct timespec t;
  clock_gettime(CLOCK_REALTIME, &t);
  return (double)t.tv_sec + t.tv_nsec * 1e-9;
}

/* ---------- status / sensor ---------- */
static void put_sensors(struct out *o, const struct rot_status *r) {
  put(o, "az_steps=%ld\naz_step_deg=%.3f\n", r->az_steps, (double)r->az_steps * AZ_DEG_PER_STEP);
  put(o, "az_enc_ok=%d\naz_count=%lld\naz_count_deg=%.3f\n", r->az_enc_ok, r->az_count, r->az_enc_deg);
  put(o, "el_steps=%ld\nel_volts=%.4f\nel_deg=%.2f\n", r->el_steps, r->el_volts, r->el);
  put(o, "joy_ok=%d\njoy_x=%.2f\njoy_y=%.2f\njoy_x_v=%.3f\njoy_y_v=%.3f\n",
      r->joy_ok, r->joy_x, r->joy_y, r->joy_x_v, r->joy_y_v);
}

int cmd_status(char *reply, int len) {
  struct rot_status r;
  struct track_status t;
  rotator_getStatus(&r);
  track_getStatus(&t);

  struct out o = { reply, len, 0 };
  reply[0] = '\0';
  put(&o, "STATUS\ntime=%.3f\n", unix_s());
  put(&o, "mode=%s\naz=%.3f\nel=%.3f\ntgt_az=%.3f\ntgt_el=%.3f\naz_speed=%.3f\nel_speed=%.3f\n",
      rotator_modeName(r.mode), r.az, r.el, r.tgt_az, r.tgt_el, r.az_speed, r.el_speed);
  put(&o, "at_target=%d\naz_limit=%d\nel_limit=%d\nel_fault=%d\n",
      r.at_target, r.az_limit, r.el_limit, r.el_fault);
  put_sensors(&o, &r);
  put(&o, "track=%s\ngp_connected=%d\ngp_az=%.3f\ngp_el=%.3f\n",
      track_modeName(t.mode), t.gp_connected, t.gp_az, t.gp_el);
  if (t.sat_loaded) {
    put_str(&o, "sat_name", t.sat_name);
    put(&o, "sat_norad=%d\nsat_tle_age=%.2f\nsat_az=%.3f\nsat_el=%.3f\n"
            "sat_range=%.1f\nsat_rate=%.4f\nsat_visible=%d\n",
        t.norad_id, t.tle_age_days, t.sat_az, t.sat_el, t.range_km, t.range_rate, t.visible);
    if (t.pass_valid)
      put(&o, "pass_aos=%.0f\npass_tca=%.0f\npass_los=%.0f\npass_max_el=%.2f\npass_aos_az=%.2f\n",
          t.aos_unix, t.tca_unix, t.los_unix, t.max_el, t.aos_az);
  }
  if (t.error[0]) put_str(&o, "track_error", t.error);
  put(&o, "gs_lat=%.6f\ngs_lon=%.6f\ngs_alt=%.1f\ngs_src=%s\n",
      t.gs_lat, t.gs_lon, t.gs_alt, t.gs_from_gps ? "gps" : "config");
  put(&o, "gps=%s\ngps_sats=%d\n", track_gpsName(t.gps_state), t.gps_sats);
  if (t.gps_clock_ok) put(&o, "gps_clock_err=%.2f\ngps_clock_sets=%d\n", t.gps_clock_err, t.gps_clock_sets);
  return o.used;
}

static int cmd_sensor(char *reply, int len) {
  struct rot_status r;
  rotator_getStatus(&r);
  struct out o = { reply, len, 0 };
  reply[0] = '\0';
  put(&o, "SENSOR\n");
  put_sensors(&o, &r);
  put(&o, "# calibration in ProjConf.h:\n"
          "AZ_DEG_PER_STEP=%.8f\nAZ_DEG_PER_COUNT=%.8f\nEL_CAL_V0=%.4f\nEL_CAL_V90=%.4f\n",
      (double)AZ_DEG_PER_STEP, (double)AZ_DEG_PER_COUNT, EL_CAL_V0, EL_CAL_V90);
  return o.used;
}

static const char help_text[] =
  "HELP\n"
  "status                  position, target, sensors, tracking\n"
  "sensor                  raw sensor values for calibration (ProjConf.h)\n"
  "target <az> <el>        go to az/el (az 0..360 or -180..180); stops tracking\n"
  "jog <daz> <del>         move the target by daz / del degrees; stops tracking\n"
  "az_zero                 brake, then call this AZ 0 (zeroes steps + encoder)\n"
  "park                    go to PARK_AZ_DEG / PARK_EL_DEG\n"
  "stop                    stop tracking, brake and hold\n"
  "manual                  stop tracking, joystick control\n"
  "track gpredict          follow GPredict (rotctld, TCP 4533)\n"
  "track tle <sat> [file]  onboard SGP4; <sat> = name or NORAD id\n"
  "track off               stop tracking\n";

/* ---------- commands ---------- */
int cmd_execute(char *line, char *reply, int len) {
  char *save = NULL;
  char *cmd = strtok_r(line, " \t\r\n", &save);
  char *a1  = strtok_r(NULL, " \t\r\n", &save);
  char *a2  = strtok_r(NULL, " \t\r\n", &save);
  char *a3  = strtok_r(NULL, " \t\r\n", &save);
  double v1, v2;

  if (!cmd) return reply_err(reply, len, "empty command");

  if (!strcasecmp(cmd, "status")) return cmd_status(reply, len);
  if (!strcasecmp(cmd, "sensor")) return cmd_sensor(reply, len);
  if (!strcasecmp(cmd, "help"))   return snprintf(reply, (size_t)len, "%s", help_text);

  if (!strcasecmp(cmd, "target")) {
    if (parse_double(a1, &v1) || parse_double(a2, &v2))
      return reply_err(reply, len, "usage: target <az> <el>");
    track_setMode(TRACK_OFF);
    rotator_setTarget(v1, v2);
    return reply_ok(reply, len);
  }
  if (!strcasecmp(cmd, "jog")) {
    if (parse_double(a1, &v1) || parse_double(a2, &v2))
      return reply_err(reply, len, "usage: jog <daz> <del> (degrees, e.g. jog 5 0)");
    track_setMode(TRACK_OFF);
    rotator_jog(v1, v2);
    return reply_ok(reply, len);
  }
  if (!strcasecmp(cmd, "az_zero")) {
    track_setMode(TRACK_OFF);
    rotator_zeroAz();
    return reply_ok(reply, len);
  }
  if (!strcasecmp(cmd, "park")) {
    track_setMode(TRACK_OFF);
    rotator_setTarget(PARK_AZ_DEG, PARK_EL_DEG);
    return reply_ok(reply, len);
  }
  if (!strcasecmp(cmd, "stop")) {
    track_setMode(TRACK_OFF);
    rotator_hold();
    return reply_ok(reply, len);
  }
  if (!strcasecmp(cmd, "manual")) {
    track_setMode(TRACK_OFF);
    rotator_setMode(ROT_MANUAL);
    return reply_ok(reply, len);
  }
  if (!strcasecmp(cmd, "track")) {
    if (a1 && !strcasecmp(a1, "gpredict"))  track_setMode(TRACK_GPREDICT);
    else if (a1 && !strcasecmp(a1, "off"))  track_setMode(TRACK_OFF);
    else if (a1 && !strcasecmp(a1, "tle") && a2) {
      if (track_setSatellite(a2, a3) < 0) {
        struct track_status t;
        track_getStatus(&t);
        return reply_err(reply, len, t.error);
      }
    } else {
      return reply_err(reply, len, "usage: track gpredict | track off | track tle <sat> [file]");
    }
    return reply_ok(reply, len);
  }

  return reply_err(reply, len, "unknown command (try: help)");
}
