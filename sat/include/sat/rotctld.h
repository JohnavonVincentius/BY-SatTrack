// rotctld.h - Minimal Hamlib rotctld-compatible TCP server.
//
// Lets GPredict (Radio/Rotator control -> Rotators -> Add, host = BeagleY IP,
// port 4533) drive the tracker directly. GPredict sends:
//   "P <az> <el>\n"  set position      -> we reply "RPRT 0\n"
//   "p\n"            get position      -> we reply "<az>\n<el>\n"
//   "S\n"            stop              -> "RPRT 0\n"
//   "q\n"            close connection
//
// GPredict 2.2.x / 2.3 on Windows sends its commands WITHOUT the "\n". A
// command with no newline is therefore taken as complete once the client has
// been quiet for ROTCTLD_IDLE_MS (GPredict waits for each reply before
// sending the next command, so it never runs into the next one).
#ifndef SAT_ROTCTLD_H
#define SAT_ROTCTLD_H

#include <stdbool.h>

typedef enum {
  ROT_EV_NONE = 0,
  ROT_EV_SET_POS,     // new target in az/el
  ROT_EV_STOP,
  ROT_EV_CONNECT,
  ROT_EV_DISCONNECT,
} rot_event_t;

#define ROTCTLD_MAX_CLIENTS 4
#define ROTCTLD_IDLE_MS     20   // unterminated command complete after this quiet time

typedef struct {
  int fd;             // -1 = free slot
  char rxbuf[512];
  int rxlen;
  long long last_rx_ms; // monotonic ms of the last data received
} rotctld_client_t;

// Several clients can be connected at once (e.g. two GPredict rotator
// windows). A connection is only closed when the client sends "q" or hangs
// up: GPredict doesn't ignore SIGPIPE, so closing its socket under it kills
// GPredict on its next send.
typedef struct {
  int listen_fd;
  rotctld_client_t c[ROTCTLD_MAX_CLIENTS];
  int nclients;       // connected clients
  // Position reported back on "p" (set from the real sensors).
  double cur_az, cur_el;
} rotctld_t;

int rotctld_open(rotctld_t *r, int port);  // 0 on success
void rotctld_close(rotctld_t *r);

// Wait up to timeout_ms for activity; handles one command (or one connect /
// disconnect) and returns what happened. For ROT_EV_SET_POS, *az / *el hold
// the requested position. CONNECT / DISCONNECT: see nclients.
rot_event_t rotctld_poll(rotctld_t *r, int timeout_ms, double *az, double *el);

#endif
