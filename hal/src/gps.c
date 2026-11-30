#define _POSIX_C_SOURCE 200809L

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <hal/gps.h>
#include <hal/uart.h>

#define LINE_MAX_LEN 96          // NMEA sentences are at most 82 characters
#define MAX_FIELDS   24
#define TIME_FRESH_S 2.0         // RMC older than this isn't used for the clock

static int  fd = -1;
static char line[LINE_MAX_LEN];
static int  line_len;
static struct gps_fix fix;

static double mono_s(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (double)t.tv_sec + t.tv_nsec * 1e-9;
}

/* days since 1970-01-01 for a civil date (proleptic Gregorian) */
static long days_from_civil(int y, int m, int d) {
  y -= m <= 2;
  long era = (y >= 0 ? y : y - 399) / 400;
  long yoe = y - era * 400;
  long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}

/* "ddmm.mmmm" + hemisphere -> signed degrees; NAN if empty */
static double parse_coord(const char *v, const char *hemi) {
  if (!*v || !*hemi) return NAN;
  double raw = atof(v);
  double deg = floor(raw / 100.0);
  deg += (raw - deg * 100.0) / 60.0;
  return (*hemi == 'S' || *hemi == 'W') ? -deg : deg;
}

/* split on ',' keeping empty fields; returns the field count */
static int split(char *s, char **f) {
  int n = 0;
  f[n++] = s;
  for (; *s && n < MAX_FIELDS; s++)
    if (*s == ',') { *s = '\0'; f[n++] = s + 1; }
  return n;
}

static int hexval(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

static void parse_gga(char **f, int n, double now) {
  if (n < 12) { fix.bad++; return; }
  int q = atoi(f[6]);                         // 0 = no fix
  double lat = parse_coord(f[2], f[3]), lon = parse_coord(f[4], f[5]);
  fix.sats = atoi(f[7]);
  fix.hdop = (float)atof(f[8]);
  fix.has_pos = q > 0 && !isnan(lat) && !isnan(lon) && *f[9];
  if (fix.has_pos) {
    fix.lat_deg = lat;
    fix.lon_deg = lon;
    fix.alt_m = atof(f[9]) + atof(f[11]);     // MSL + geoid separation = ellipsoid height
    fix.pos_mono = now;
  }
}

static void parse_rmc(char **f, int n, double now) {
  if (n < 10) { fix.bad++; return; }
  const char *t = f[1], *d = f[9];
  fix.has_time = *f[2] == 'A' && strlen(t) >= 6 && strlen(d) == 6;
  if (!fix.has_time) return;
  int hh = (t[0] - '0') * 10 + (t[1] - '0'), mi = (t[2] - '0') * 10 + (t[3] - '0');
  double ss = atof(t + 4);
  int dd = (d[0] - '0') * 10 + (d[1] - '0'), mo = (d[2] - '0') * 10 + (d[3] - '0');
  int yy = 2000 + (d[4] - '0') * 10 + (d[5] - '0');
  fix.utc = (double)days_from_civil(yy, mo, dd) * 86400.0 + hh * 3600.0 + mi * 60.0 + ss;
  fix.utc_mono = now;
}

/* one sentence without the line ending: "$GPGGA,...*hh" */
static void parse_sentence(char *s) {
  char *star = strrchr(s, '*');
  if (s[0] != '$' || !star || hexval(star[1]) < 0 || hexval(star[2]) < 0) { fix.bad++; return; }
  unsigned char sum = 0;
  for (char *c = s + 1; c < star; c++) sum ^= (unsigned char)*c;
  if (sum != (hexval(star[1]) << 4 | hexval(star[2]))) { fix.bad++; return; }
  *star = '\0';

  char *f[MAX_FIELDS];
  int n = split(s + 1, f);
  if (strlen(f[0]) != 5) { fix.bad++; return; }   // talker (2) + type (3)
  const char *type = f[0] + 2;
  double now = mono_s();
  fix.sentences++;
  fix.rx_mono = now;
  if (!strcmp(type, "GGA"))      parse_gga(f, n, now);
  else if (!strcmp(type, "RMC")) parse_rmc(f, n, now);
}

int gps_feed(const char *data, int len) {
  int done = 0;
  for (int i = 0; i < len; i++) {
    char c = data[i];
    if (c == '$') line_len = 0;                   // a new sentence always restarts
    if (c == '\r' || c == '\n') {
      if (line_len > 0) {
        line[line_len] = '\0';
        parse_sentence(line);
        done++;
      }
      line_len = 0;
    } else if (line_len < LINE_MAX_LEN - 1) {
      line[line_len++] = c;
    } else {
      line_len = 0;                               // too long: not NMEA, drop it
      fix.bad++;
    }
  }
  return done;
}

int gps_init(const char *dev, int baud) {
  memset(&fix, 0, sizeof fix);
  line_len = 0;
  fd = uart_open(dev, baud);
  return fd < 0 ? -1 : 0;
}

void gps_close(void) {
  uart_close(fd);
  fd = -1;
}

int gps_update(void) {
  if (fd < 0) return -1;
  char buf[256];
  int n;
  while ((n = uart_read(fd, buf, sizeof buf, 0)) > 0) gps_feed(buf, n);
  return n < 0 ? -1 : 0;
}

void gps_get(struct gps_fix *out) { *out = fix; }

double gps_nowUtc(void) {
  if (!fix.has_time) return 0;
  double age = mono_s() - fix.utc_mono;
  return age > TIME_FRESH_S ? 0 : fix.utc + age;
}

int gps_setSystemClock(double max_err_s, double *err_s) {
  double gps = gps_nowUtc();
  if (gps == 0) return -1;
  struct timespec now;
  clock_gettime(CLOCK_REALTIME, &now);
  double err = (double)now.tv_sec + now.tv_nsec * 1e-9 - gps;
  if (err_s) *err_s = err;
  if (fabs(err) <= max_err_s) return 0;

  struct timespec t = { (time_t)floor(gps), (long)((gps - floor(gps)) * 1e9) };
  return clock_settime(CLOCK_REALTIME, &t) < 0 ? -2 : 1;
}
