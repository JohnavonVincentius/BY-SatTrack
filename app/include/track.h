#ifndef _TRACK_H_
#define _TRACK_H_

/*
 * Tracking: decides where the rotator should point and feeds rotator_setTarget().
 * Runs in its own thread, built on the sat/ library.
 *
 *   TRACK_OFF       no tracking; the rotator is left to manual / UDP targets
 *   TRACK_GPREDICT  GPredict does the orbit math and sends targets over the
 *                   Hamlib rotctld protocol (TCP TRACK_ROTCTLD_PORT)
 *   TRACK_TLE       onboard SGP4 from a TLE file. Follows the satellite while
 *                   it is above TRACK_MIN_EL_DEG, otherwise waits at the next
 *                   pass's AOS azimuth.
 *
 * The rotctld server always runs: GPredict can connect and read the real
 * position in any mode, but its targets are only obeyed in TRACK_GPREDICT.
 *
 * GPS (hal/gps.h, GPS_UART): the thread also polls the GPS. With a fix of
 * GPS_MIN_SATS+ satellites it sets the ground-station location (otherwise
 * OBS_* in ProjConf.h), and every GPS_CLOCK_CHECK_S it sets the board clock
 * if it is off by more than GPS_CLOCK_MAX_ERR_S (sattrack must run as root).
 * All functions are thread-safe.
 */

#include <stddef.h>

enum track_mode { TRACK_OFF, TRACK_GPREDICT, TRACK_TLE };
enum gps_state  { GPS_NONE, GPS_NO_DATA, GPS_NO_FIX, GPS_FIX };   // no UART / silent / no fix / fix

struct track_status {
  enum track_mode mode;

  /* GPredict */
  int    gp_connected;         // rotctld clients connected (0 = none)
  double gp_az, gp_el;          // last target received

  /* onboard (TLE) */
  int    sat_loaded;
  char   sat_name[32];
  int    norad_id;
  double tle_age_days;
  double sat_az, sat_el;        // where the satellite is now
  double range_km, range_rate;  // km, km/s
  int    visible;               // above TRACK_MIN_EL_DEG
  int    pass_valid;            // next / current pass below
  double aos_unix, los_unix, tca_unix;
  double max_el, aos_az;
  char   error[128];            // last error ("" if none)

  /* ground station + GPS */
  double gs_lat, gs_lon, gs_alt; // location in use (deg, deg, m)
  int    gs_from_gps;           // 1 = from the GPS, 0 = OBS_* in ProjConf.h
  enum gps_state gps_state;
  int    gps_sats;
  int    gps_clock_ok;          // GPS time has been compared with the board clock
  double gps_clock_err;         // board - GPS at the last check, s
  int    gps_clock_sets;        // times the clock was set from GPS
};

int  track_init(void);          // opens the rotctld server; 0 on success
int  track_start(void);
void track_shutdown(void);

void track_setMode(enum track_mode mode);   // GPREDICT / TLE put the rotator on hold first
/* Load a satellite (name substring or NORAD id) from 'tle_file' (NULL = the
 * last one used, initially TRACK_TLE_FILE) and switch to TRACK_TLE. */
int  track_setSatellite(const char *select, const char *tle_file);

void        track_getStatus(struct track_status *out);
const char *track_modeName(enum track_mode mode);
const char *track_gpsName(enum gps_state g);

#endif
