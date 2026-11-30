#ifndef _GPS_H_
#define _GPS_H_

/*
 * GPS module on a UART (hal/uart.h): reads and decodes NMEA 0183.
 *
 *   $xxGGA  fix quality, position, satellites, altitude
 *   $xxRMC  UTC time + date, fix status
 * (any talker: GP, GN, GL, ...). Sentences with a bad checksum are dropped.
 *
 * Poll gps_update() regularly (e.g. every 100 ms); it never blocks. Not
 * thread-safe: use it from one thread.
 */

struct gps_fix {
  int    has_pos;         // last GGA had a fix
  double lat_deg;         // +N
  double lon_deg;         // +E
  double alt_m;           // above the WGS-84 ellipsoid (MSL altitude + geoid separation)
  int    sats;            // satellites used
  float  hdop;
  double pos_mono;        // CLOCK_MONOTONIC s of that GGA

  int    has_time;        // last RMC was valid (status A, with date)
  double utc;             // unix time (s) of that RMC's fix
  double utc_mono;        // CLOCK_MONOTONIC s when it arrived

  double rx_mono;         // last good sentence (0 = none yet)
  unsigned long sentences, bad;   // good sentences / checksum or format errors
};

int  gps_init(const char *dev, int baud);   // open the UART; 0 on success
void gps_close(void);

int  gps_update(void);                      // read + decode what's waiting; -1 on UART error
int  gps_feed(const char *data, int len);   // decode raw NMEA bytes (gps_update uses this)
void gps_get(struct gps_fix *out);

/* Current UTC from the last valid RMC + the time since it arrived; 0 if none.
 * Good to a few 100 ms (the sentence arrives after the second it reports). */
double gps_nowUtc(void);

/* If GPS time is valid and the system clock is off by more than max_err_s,
 * set CLOCK_REALTIME (needs root / CAP_SYS_TIME). *err_s = system - GPS.
 * Returns 1 = clock set, 0 = within max_err_s, -1 = no GPS time,
 * -2 = setting the clock failed (*err_s is still valid; errno says why). */
int  gps_setSystemClock(double max_err_s, double *err_s);

#endif
