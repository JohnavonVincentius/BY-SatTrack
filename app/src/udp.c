#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "ProjConf.h"
#include "cmd.h"
#include "rotator.h"
#include "track.h"
#include "udp.h"

#define RX_MAX   256
#define TX_MAX   4096

static int        sock = -1;
static pthread_t  thread;
static atomic_int running;

static struct {
  struct sockaddr_in addr;
  double expires;            // monotonic s; 0 = free slot
} subs[UDP_MAX_SUBS];

static double mono_s(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (double)t.tv_sec + t.tv_nsec * 1e-9;
}

/* ---------- datagrams ---------- */
static void send_to(const struct sockaddr_in *to, const char *msg, int len) {
  sendto(sock, msg, (size_t)len, 0, (const struct sockaddr *)to, sizeof *to);
}

static int same_addr(const struct sockaddr_in *a, const struct sockaddr_in *b) {
  return a->sin_addr.s_addr == b->sin_addr.s_addr && a->sin_port == b->sin_port;
}

static void subscribe(const struct sockaddr_in *from, int on) {
  double now = mono_s();
  int free_slot = -1;
  for (int i = 0; i < UDP_MAX_SUBS; i++) {
    if (subs[i].expires > 0 && same_addr(&subs[i].addr, from)) {
      subs[i].expires = on ? now + UDP_SUB_TIMEOUT_S : 0;
      return;
    }
    if (subs[i].expires <= now && free_slot < 0) free_slot = i;
  }
  if (!on) return;
  if (free_slot < 0) free_slot = 0;            // full: replace the first slot
  subs[free_slot].addr = *from;
  subs[free_slot].expires = now + UDP_SUB_TIMEOUT_S;
}

static void handle(char *msg, const struct sockaddr_in *from) {
  char reply[TX_MAX];
  char word[16] = "";
  sscanf(msg, "%15s", word);
  if (!strcasecmp(word, "subscribe") || !strcasecmp(word, "unsubscribe")) {
    subscribe(from, !strcasecmp(word, "subscribe"));
    int n = snprintf(reply, sizeof reply, "OK\n");
    send_to(from, reply, n);
    return;
  }
  send_to(from, reply, cmd_execute(msg, reply, sizeof reply));
}

static void push_status(void) {
  double now = mono_s();
  char buf[TX_MAX];
  int n = -1;
  for (int i = 0; i < UDP_MAX_SUBS; i++) {
    if (subs[i].expires <= now) continue;
    if (n < 0) n = cmd_status(buf, sizeof buf);
    send_to(&subs[i].addr, buf, n);
  }
}

static void *udp_thread(void *arg) {
  (void)arg;
  double next_push = mono_s();

  while (atomic_load(&running)) {
    double wait = next_push - mono_s();
    if (wait < 0) wait = 0;
    if (wait > 0.25) wait = 0.25;                 // re-check 'running' regularly
    struct timeval tv = { (time_t)wait, (suseconds_t)((wait - (time_t)wait) * 1e6) };
    fd_set rf;
    FD_ZERO(&rf);
    FD_SET(sock, &rf);

    if (select(sock + 1, &rf, NULL, NULL, &tv) > 0 && FD_ISSET(sock, &rf)) {
      char msg[RX_MAX];
      struct sockaddr_in from;
      socklen_t flen = sizeof from;
      ssize_t n = recvfrom(sock, msg, sizeof msg - 1, 0, (struct sockaddr *)&from, &flen);
      if (n > 0) {
        msg[n] = '\0';
        handle(msg, &from);
      }
    }

    if (mono_s() >= next_push) {
      push_status();
      next_push += UDP_PUSH_MS / 1000.0;
      if (next_push < mono_s()) next_push = mono_s() + UDP_PUSH_MS / 1000.0;
    }
  }
  return NULL;
}

/* ---------- public API ---------- */
int udp_init(void) {
  sock = socket(AF_INET, SOCK_DGRAM, 0);
  if (sock < 0) { perror("udp: socket"); return -1; }

  struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(UDP_PORT) };
  if (inet_pton(AF_INET, UDP_BIND_ADDR, &a.sin_addr) != 1) {
    fprintf(stderr, "udp: bad UDP_BIND_ADDR %s\n", UDP_BIND_ADDR);
    goto fail;
  }
  if (bind(sock, (struct sockaddr *)&a, sizeof a) < 0) {
    perror("udp: bind");
    goto fail;
  }
  return 0;

fail:
  close(sock);
  sock = -1;
  return -1;
}

int udp_start(void) {
  if (sock < 0) return -1;
  atomic_store(&running, 1);
  if (pthread_create(&thread, NULL, udp_thread, NULL) != 0) {
    atomic_store(&running, 0);
    return -1;
  }
  return 0;
}

void udp_shutdown(void) {
  if (atomic_exchange(&running, 0)) pthread_join(thread, NULL);
  if (sock >= 0) close(sock);
  sock = -1;
}
