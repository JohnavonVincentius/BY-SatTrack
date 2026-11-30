// rotctld.c - Minimal Hamlib rotctld-compatible TCP server (see rotctld.h)
#define _POSIX_C_SOURCE 200809L
#include "sat/rotctld.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

static long long now_ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

int rotctld_open(rotctld_t *r, int port) {
  memset(r, 0, sizeof(*r));
  for (int i = 0; i < ROTCTLD_MAX_CLIENTS; i++)
    r->c[i].fd = -1;
  r->listen_fd = socket(AF_INET, SOCK_STREAM, 0);
  if (r->listen_fd < 0) {
    perror("socket");
    return -1;
  }
  int yes = 1;
  setsockopt(r->listen_fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
  struct sockaddr_in a = {0};
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_ANY);
  a.sin_port = htons((unsigned short)port);
  if (bind(r->listen_fd, (struct sockaddr *)&a, sizeof(a)) < 0 ||
      listen(r->listen_fd, ROTCTLD_MAX_CLIENTS) < 0) {
    perror("bind/listen");
    close(r->listen_fd);
    r->listen_fd = -1;
    return -1;
  }
  return 0;
}

static void drop_client(rotctld_t *r, rotctld_client_t *c) {
  if (c->fd < 0)
    return;
  close(c->fd);
  c->fd = -1;
  c->rxlen = 0;
  r->nclients--;
}

void rotctld_close(rotctld_t *r) {
  for (int i = 0; i < ROTCTLD_MAX_CLIENTS; i++)
    drop_client(r, &r->c[i]);
  if (r->listen_fd >= 0)
    close(r->listen_fd);
  r->listen_fd = -1;
}

// MSG_NOSIGNAL: a client that went away must not kill us with SIGPIPE
static void reply(rotctld_client_t *c, const char *s) {
  if (c->fd >= 0)
    (void)!send(c->fd, s, strlen(s), MSG_NOSIGNAL);
}

// GPredict running under a comma-decimal locale may send "P 123,45 10,00".
// Returns 0 and the value, or -1 if there is no number.
static int parse_num(char **p, double *out) {
  char *s = *p;
  while (*s == ' ' || *s == '\t')
    s++;
  char tmp[32];
  int i = 0;
  while (*s && *s != ' ' && *s != '\t' && i < 31) {
    tmp[i++] = (*s == ',') ? '.' : *s;
    s++;
  }
  tmp[i] = '\0';
  *p = s;
  char *end;
  *out = strtod(tmp, &end);
  return (i == 0 || *end) ? -1 : 0;
}

static rot_event_t handle_line(rotctld_t *r, rotctld_client_t *c, char *line,
                               double *az, double *el) {
  char buf[96];
  while (*line == ' ')
    line++;

  if (line[0] == 'P' || strncmp(line, "\\set_pos", 8) == 0) {
    char *p = line + (line[0] == 'P' ? 1 : 8);
    if (parse_num(&p, az) < 0 || parse_num(&p, el) < 0) {
      reply(c, "RPRT -1\n"); // Hamlib -RIG_EINVAL: bad argument
      return ROT_EV_NONE;
    }
    reply(c, "RPRT 0\n");
    return ROT_EV_SET_POS;
  }
  if (line[0] == 'p' || strncmp(line, "\\get_pos", 8) == 0) {
    snprintf(buf, sizeof(buf), "%.2f\n%.2f\n", r->cur_az, r->cur_el);
    reply(c, buf);
    return ROT_EV_NONE;
  }
  if (line[0] == 'S' || strncmp(line, "\\stop", 5) == 0) {
    reply(c, "RPRT 0\n");
    return ROT_EV_STOP;
  }
  if (line[0] == 'q' || line[0] == 'Q') {
    drop_client(r, c);
    return ROT_EV_DISCONNECT;
  }
  if (line[0] == '_' || strncmp(line, "\\get_info", 9) == 0) {
    reply(c, "BeagleY-AI SatTrack\n");
    return ROT_EV_NONE;
  }
  if (line[0] == '\0')
    return ROT_EV_NONE;
  reply(c, "RPRT -4\n"); // not implemented
  return ROT_EV_NONE;
}

// Take one complete line out of c's buffer and handle it. Returns 1 if there was one.
static int take_line(rotctld_t *r, rotctld_client_t *c, rot_event_t *ev,
                     double *az, double *el) {
  char *nl = memchr(c->rxbuf, '\n', (size_t)c->rxlen);
  if (!nl)
    return 0;
  *nl = '\0';
  if (nl > c->rxbuf && nl[-1] == '\r')
    nl[-1] = '\0';
  char line[512];
  snprintf(line, sizeof(line), "%s", c->rxbuf);
  int used = (int)(nl - c->rxbuf) + 1;
  memmove(c->rxbuf, c->rxbuf + used, (size_t)(c->rxlen - used));
  c->rxlen -= used;
  *ev = handle_line(r, c, line, az, el);
  return 1;
}

// A client sent data without a newline and then went quiet: it is a whole
// command (or several run together, e.g. "pS"). Put a newline before each
// command letter and one at the end, so take_line() can handle them.
static void terminate_idle(rotctld_client_t *c) {
  char out[sizeof(c->rxbuf)];
  int n = 0, in_name = 0;     // inside a long name like "\\set_pos"
  for (int i = 0; i < c->rxlen && n < (int)sizeof(out) - 2; i++) {
    char ch = c->rxbuf[i];
    int starts = ch == '\\' || (!in_name && ch && strchr("pPSqQ_", ch));
    if (starts && n > 0 && out[n - 1] != '\n')
      out[n++] = '\n';
    if (ch == '\\')
      in_name = 1;
    else if (ch == ' ' || ch == '\t')
      in_name = 0;
    out[n++] = ch;
  }
  out[n++] = '\n';
  memcpy(c->rxbuf, out, (size_t)n);
  c->rxlen = n;
}

rot_event_t rotctld_poll(rotctld_t *r, int timeout_ms, double *az, double *el) {
  rot_event_t ev = ROT_EV_NONE;
  long long now = now_ms();

  // A complete line may already be buffered from a previous read, or an
  // unterminated command may have gone quiet (Windows GPredict)
  for (int i = 0; i < ROTCTLD_MAX_CLIENTS; i++) {
    rotctld_client_t *c = &r->c[i];
    if (c->fd < 0 || c->rxlen == 0)
      continue;
    if (!memchr(c->rxbuf, '\n', (size_t)c->rxlen) && now - c->last_rx_ms >= ROTCTLD_IDLE_MS)
      terminate_idle(c);
    if (take_line(r, c, &ev, az, el))
      return ev;
    long long left = ROTCTLD_IDLE_MS - (now - c->last_rx_ms);  // wake up when it goes idle
    if (left < 1)
      left = 1;
    if (left < timeout_ms)
      timeout_ms = (int)left;
  }

  fd_set rf;
  FD_ZERO(&rf);
  int maxfd = r->listen_fd;
  FD_SET(r->listen_fd, &rf);
  for (int i = 0; i < ROTCTLD_MAX_CLIENTS; i++) {
    if (r->c[i].fd < 0)
      continue;
    FD_SET(r->c[i].fd, &rf);
    if (r->c[i].fd > maxfd)
      maxfd = r->c[i].fd;
  }
  struct timeval tv = {timeout_ms / 1000, (timeout_ms % 1000) * 1000};
  if (select(maxfd + 1, &rf, NULL, NULL, &tv) <= 0)
    return ROT_EV_NONE;

  // read everything that arrived; handle at most one line now
  int handled = 0;
  for (int i = 0; i < ROTCTLD_MAX_CLIENTS; i++) {
    rotctld_client_t *c = &r->c[i];
    if (c->fd < 0 || !FD_ISSET(c->fd, &rf))
      continue;
    ssize_t k = recv(c->fd, c->rxbuf + c->rxlen,
                     sizeof(c->rxbuf) - 1 - (size_t)c->rxlen, 0);
    if (k <= 0) {
      drop_client(r, c); // the client hung up
      if (!handled) { ev = ROT_EV_DISCONNECT; handled = 1; }
      continue;
    }
    c->rxlen += (int)k;
    c->last_rx_ms = now_ms();
    if (c->rxlen >= (int)sizeof(c->rxbuf) - 1)
      c->rxlen = 0; // no newline in 511 bytes: garbage, discard
    if (!handled && take_line(r, c, &ev, az, el))
      handled = 1;
  }
  if (handled)
    return ev;

  if (FD_ISSET(r->listen_fd, &rf)) {
    int fd = accept(r->listen_fd, NULL, NULL);
    if (fd < 0)
      return ROT_EV_NONE;
    for (int i = 0; i < ROTCTLD_MAX_CLIENTS; i++) {
      if (r->c[i].fd < 0) {
        r->c[i].fd = fd;
        r->c[i].rxlen = 0;
        r->nclients++;
        return ROT_EV_CONNECT;
      }
    }
    close(fd); // full: refuse the newcomer, never drop a working client
  }
  return ROT_EV_NONE;
}
