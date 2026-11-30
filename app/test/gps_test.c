/*
 * gps_test - check the GPS module on GPS_UART (hal/gps): prints the raw NMEA
 * and the decoded fix / time once a second.
 *
 *   ./gps_test          decoded fix only
 *   ./gps_test raw      also echo the raw NMEA
 *
 * No data at all: check TX/RX are crossed (GPS TX -> board RX), GPS_BAUD,
 * and that the UART is enabled and not used by a serial console.
 */
#define _POSIX_C_SOURCE 200809L

#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "../src/ProjConf.h"
#include <hal/gps.h>
#include <hal/uart.h>

static volatile sig_atomic_t running = 1;
static void on_sigint(int s) { (void)s; running = 0; }

int main(int argc, char **argv) {
  signal(SIGINT, on_sigint);
  int raw = argc > 1 && !strcmp(argv[1], "raw");

  /* raw mode reads the UART itself and hands the bytes to the decoder */
  int fd = -1;
  if (raw) {
    if ((fd = uart_open(GPS_UART, GPS_BAUD)) < 0) return 1;
  } else if (gps_init(GPS_UART, GPS_BAUD) < 0) {
    return 1;
  }
  printf("Listening on %s at %d baud (Ctrl+C to stop)\n", GPS_UART, GPS_BAUD);

  time_t last = 0;
  while (running) {
    if (raw) {
      char buf[256];
      int n = uart_read(fd, buf, sizeof buf, 100);
      if (n > 0) { fwrite(buf, 1, (size_t)n, stdout); gps_feed(buf, n); }
    } else {
      gps_update();
      struct timespec t = { 0, 100000000L };
      nanosleep(&t, NULL);
    }

    if (time(NULL) != last) {
      last = time(NULL);
      struct gps_fix f;
      gps_get(&f);
      double utc = gps_nowUtc();
      char ts[32] = "no time";
      if (utc > 0) {
        time_t s = (time_t)utc;
        strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S UTC", gmtime(&s));
      }
      printf("%s[%lu ok, %lu bad] %s | %s %.6f %.6f alt %.1f m | %d sats hdop %.1f | %s\n",
             raw ? "\n" : "", f.sentences, f.bad, f.rx_mono > 0 ? "data" : "NO DATA",
             f.has_pos ? "FIX" : "no fix", f.lat_deg, f.lon_deg, f.alt_m, f.sats, f.hdop, ts);
      fflush(stdout);
    }
  }
  if (raw) uart_close(fd);
  else gps_close();
  return 0;
}
