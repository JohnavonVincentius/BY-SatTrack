#define _POSIX_C_SOURCE 200809L

#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "sat/observer.h"
#include "sat/rotctld.h"
#include "sat/sgp4.h"
#include "sat/timeutil.h"
#include "sat/tle.h"

#include "ProjConf.h"
#include <hal/gps.h>
#include "motion.h"
#include "rotator.h"
#include "track.h"

#define POLL_MS        100     // rotctld wait per loop
#define PASS_RETRY_S   60.0    // no pass found: search again after this
#define SEC_PER_DAY    86400.0

static pthread_t       thread;
static atomic_int      running;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

static rotctld_t rot;
static int       rot_ok;
static observer_t obs = { OBS_LAT_DEG, OBS_LON_DEG, OBS_ALT_M };   // thread only (after start)
static int       gps_ok;            // UART opened

/* ---- shared (guarded by lock) ---- */
static enum track_mode mode = TRACK_OFF;
static sgp4_sat_t      new_sat;          // handed to the thread by track_setSatellite
static int             new_sat_ready;
static char            tle_path[256] = TRACK_TLE_FILE;
static struct track_status st;

/* ---- thread only ---- */
static sgp4_sat_t sat;
static int        sat_ok;
static pass_t     pass;
static int        pass_valid;
static double     pass_retry_jd;

static double mono_s(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (double)t.tv_sec + t.tv_nsec * 1e-9;
}

static void set_error(const char *msg) {
  pthread_mutex_lock(&lock);
  snprintf(st.error, sizeof st.error, "%s", msg);
  pthread_mutex_unlock(&lock);
}

/* ---------- GPS: ground-station location + board clock ---------- */
static double ground_m(const observer_t *a, double lat, double lon) {
  const double m_per_deg = 111320.0;
  double dy = (lat - a->lat_deg) * m_per_deg;
  double dx = (lon - a->lon_deg) * m_per_deg * cos(a->lat_deg * 3.14159265358979 / 180.0);
  return hypot(dx, dy);
}

static void gps_step(void) {
  static double next_clock_check;
  static int    have_gps_pos;
  if (!gps_ok) return;
  if (gps_update() < 0) return;

  struct gps_fix f;
  gps_get(&f);
  double now = mono_s();
  int alive = f.rx_mono > 0 && now - f.rx_mono < GPS_TIMEOUT_S;
  int good  = alive && f.has_pos && f.sats >= GPS_MIN_SATS && now - f.pos_mono < GPS_TIMEOUT_S;
  int redo_pass = 0;

  /* location: first good fix, then only when it really moved (GPS noise ~5 m) */
  if (good && (!have_gps_pos || ground_m(&obs, f.lat_deg, f.lon_deg) > GPS_MOVE_M)) {
    obs.lat_deg = f.lat_deg;
    obs.lon_deg = f.lon_deg;
    obs.alt_m   = f.alt_m;
    have_gps_pos = 1;
    redo_pass = 1;
    printf("\ngps: ground station %.5f, %.5f, %.0f m (%d sats)\n",
           obs.lat_deg, obs.lon_deg, obs.alt_m, f.sats);
  }

  /* clock */
  double err = 0;
  if (now >= next_clock_check) {
    static int warned;
    int rc = gps_setSystemClock(GPS_CLOCK_MAX_ERR_S, &err);
    if (rc != -1) next_clock_check = now + GPS_CLOCK_CHECK_S;   // no GPS time yet: try every loop
    if (rc == 1) {
      redo_pass = 1;
      printf("\ngps: board clock was off by %+.1f s - set from GPS\n", err);
    } else if (rc == -2 && !warned) {
      warned = 1;
      perror("\ngps: board clock is off but can't be set (run as root)");
    }
    pthread_mutex_lock(&lock);
    if (rc != -1) { st.gps_clock_err = err; st.gps_clock_ok = 1; }
    if (rc == 1) st.gps_clock_sets++;
    pthread_mutex_unlock(&lock);
  }

  if (redo_pass) { pass_valid = 0; pass_retry_jd = 0; }   // new place / time: new pass

  pthread_mutex_lock(&lock);
  st.gps_state = !alive ? GPS_NO_DATA : good ? GPS_FIX : GPS_NO_FIX;
  st.gps_sats  = f.sats;
  st.gs_lat = obs.lat_deg;
  st.gs_lon = obs.lon_deg;
  st.gs_alt = obs.alt_m;
  st.gs_from_gps = have_gps_pos;
  pthread_mutex_unlock(&lock);
}

/* ---------- onboard SGP4 ---------- */
static void tle_step(void) {
  double jd = jd_now();
  look_t l;
  int err = look_angles(&sat, &obs, jd, &l);
  if (err) {
    set_error(sgp4_strerror(err));
    return;
  }
  int visible = l.el_deg >= TRACK_MIN_EL_DEG;

  /* next pass: keep it until it's over, then look for the following one */
  if (pass_valid && jd > pass.los_jd) pass_valid = 0;
  if (!pass_valid && jd >= pass_retry_jd) {
    pass_valid = next_pass(&sat, &obs, jd, TRACK_PASS_SEARCH_H, TRACK_MIN_EL_DEG, &pass) == 0;
    if (!pass_valid) pass_retry_jd = jd + PASS_RETRY_S / SEC_PER_DAY;
  }

  if (visible)
    rotator_setTarget(l.az_deg, l.el_deg);
  else if (pass_valid && pass.aos_jd > jd)
    rotator_setTarget(pass.aos_az_deg, TRACK_PREPOS_EL_DEG);   // wait for AOS
  /* else: just set / no pass found - leave the rotator where it is */

  pthread_mutex_lock(&lock);
  st.sat_az = l.az_deg;
  st.sat_el = l.el_deg;
  st.range_km = l.range_km;
  st.range_rate = l.range_rate;
  st.visible = visible;
  st.tle_age_days = jd - sat.epoch_jd;
  st.pass_valid = pass_valid;
  if (pass_valid) {
    st.aos_unix = unix_from_jd(pass.aos_jd);
    st.los_unix = unix_from_jd(pass.los_jd);
    st.tca_unix = unix_from_jd(pass.tca_jd);
    st.max_el = pass.max_el_deg;
    st.aos_az = pass.aos_az_deg;
  }
  st.error[0] = '\0';
  pthread_mutex_unlock(&lock);
}

/* ---------- GPredict (rotctld) ---------- */
static void handle_rotctld(enum track_mode m) {
  struct rot_status rs;
  rotator_getStatus(&rs);
  rot.cur_az = TRACK_GPREDICT_AZ_180 ? wrap180(rs.az) : wrap360(rs.az);   // GPredict's "p" query
  rot.cur_el = rs.el;

  double az = 0, el = 0;
  rot_event_t ev = rotctld_poll(&rot, POLL_MS, &az, &el);
  switch (ev) {
  case ROT_EV_CONNECT:
  case ROT_EV_DISCONNECT:
    pthread_mutex_lock(&lock);
    st.gp_connected = rot.nclients;            // number of rotctld clients
    pthread_mutex_unlock(&lock);
    break;
  case ROT_EV_SET_POS:
    az = wrap360(az);                              // GPredict may send -180..180
    if (el < 0) el = 0;
    if (el > 90) el = 90;
    pthread_mutex_lock(&lock);
    st.gp_az = az;
    st.gp_el = el;
    pthread_mutex_unlock(&lock);
    if (m == TRACK_GPREDICT) rotator_setTarget(az, el);
    break;
  case ROT_EV_STOP:
    if (m == TRACK_GPREDICT) rotator_hold();
    break;
  default:
    break;
  }
}

static void *track_thread(void *arg) {
  (void)arg;
  double next_tle = 0;

  while (atomic_load(&running)) {
    pthread_mutex_lock(&lock);
    enum track_mode m = mode;
    if (new_sat_ready) {
      sat = new_sat;
      sat_ok = 1;
      pass_valid = 0;
      pass_retry_jd = 0;
      new_sat_ready = 0;
      next_tle = 0;
    }
    pthread_mutex_unlock(&lock);

    gps_step();

    if (rot_ok) {
      handle_rotctld(m);
    } else {
      struct timespec t = { 0, POLL_MS * 1000000L };
      nanosleep(&t, NULL);
    }

    if (m == TRACK_TLE && sat_ok && mono_s() >= next_tle) {
      next_tle = mono_s() + TRACK_TLE_PERIOD_S;
      tle_step();
    }
  }
  return NULL;
}

/* ---------- public API ---------- */
int track_init(void) {
  rot_ok = rotctld_open(&rot, TRACK_ROTCTLD_PORT) == 0;
  if (!rot_ok)
    fprintf(stderr, "track: rotctld port %d unavailable - GPredict disabled\n", TRACK_ROTCTLD_PORT);
  gps_ok = gps_init(GPS_UART, GPS_BAUD) == 0;
  if (!gps_ok)
    fprintf(stderr, "track: GPS on %s unavailable - using OBS_* and the system clock\n", GPS_UART);
  pthread_mutex_lock(&lock);
  st.mode = mode;
  st.gps_state = gps_ok ? GPS_NO_DATA : GPS_NONE;
  st.gs_lat = obs.lat_deg;
  st.gs_lon = obs.lon_deg;
  st.gs_alt = obs.alt_m;
  pthread_mutex_unlock(&lock);
  return 0;
}

int track_start(void) {
  atomic_store(&running, 1);
  if (pthread_create(&thread, NULL, track_thread, NULL) != 0) {
    atomic_store(&running, 0);
    return -1;
  }
  return 0;
}

void track_shutdown(void) {
  if (atomic_exchange(&running, 0)) pthread_join(thread, NULL);
  if (rot_ok) rotctld_close(&rot);
  rot_ok = 0;
  if (gps_ok) gps_close();
  gps_ok = 0;
}

void track_setMode(enum track_mode m) {
  pthread_mutex_lock(&lock);
  enum track_mode old = mode;
  mode = m;
  st.mode = m;
  pthread_mutex_unlock(&lock);
  if (m != TRACK_OFF && m != old) rotator_hold();   // targets take over from here
}

int track_setSatellite(const char *select, const char *tle_file) {
  char path[sizeof tle_path];
  pthread_mutex_lock(&lock);
  if (tle_file && *tle_file) snprintf(tle_path, sizeof tle_path, "%s", tle_file);
  snprintf(path, sizeof path, "%s", tle_path);
  pthread_mutex_unlock(&lock);

  sgp4_sat_t s;
  if (tle_load_file(path, select, &s) != 0) {
    char msg[sizeof tle_path + 64];
    snprintf(msg, sizeof msg, "satellite '%s' not found in %s", select ? select : "", path);
    set_error(msg);
    return -1;
  }

  pthread_mutex_lock(&lock);
  new_sat = s;
  new_sat_ready = 1;
  st.sat_loaded = 1;
  snprintf(st.sat_name, sizeof st.sat_name, "%s", s.name);
  st.norad_id = s.norad_id;
  double age = jd_now() - s.epoch_jd;
  st.tle_age_days = age;
  st.pass_valid = st.visible = 0;
  st.error[0] = '\0';
  pthread_mutex_unlock(&lock);

  if (age > 7.0)
    fprintf(stderr, "track: TLE for %s is %.1f days old - run fetch_tle.sh\n", s.name, age);
  track_setMode(TRACK_TLE);
  return 0;
}

void track_getStatus(struct track_status *out) {
  pthread_mutex_lock(&lock);
  *out = st;
  pthread_mutex_unlock(&lock);
}

const char *track_gpsName(enum gps_state g) {
  switch (g) {
  case GPS_NO_DATA: return "nodata";
  case GPS_NO_FIX:  return "nofix";
  case GPS_FIX:     return "fix";
  case GPS_NONE:
  default:          return "none";
  }
}

const char *track_modeName(enum track_mode m) {
  switch (m) {
  case TRACK_GPREDICT: return "gpredict";
  case TRACK_TLE:      return "tle";
  case TRACK_OFF:
  default:             return "off";
  }
}
