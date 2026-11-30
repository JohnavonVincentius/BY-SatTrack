#include <errno.h>
#include <sched.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <hal/stepper.h>

#define NS_PER_SEC 1000000000LL
#define IDLE_POLL_NS 2000000LL
#define RECHECK_NS   1000000LL   // max wait before re-reading the speed

static long long now_ns(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec * NS_PER_SEC + t.tv_nsec;
}

static void sleep_until(long long ns) {
  struct timespec t = { ns / NS_PER_SEC, ns % NS_PER_SEC };
  while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, NULL) == EINTR) {}
}

static void sleep_us(long us) { sleep_until(now_ns() + us * 1000LL); }

static void *stepper_thread(void *arg) {
  struct stepper *s = arg;
  struct sched_param sp = { .sched_priority = STEPPER_RT_PRIORITY };
  pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);   // ignored if not root

  int cur_dir = 0;
  long long last = 0;   // time of the previous STEP (0 = step right away)

  /* The next STEP is due one period (at the *current* rate) after the last
   * one. While waiting, wake at least every RECHECK_NS so a speed change
   * takes effect immediately instead of after a long low-speed period -
   * otherwise ramping up from a few Hz stalls the motor, then it jumps. */
  while (atomic_load(&s->running)) {
    int hz = atomic_load(&s->hz);
    if (abs(hz) < STEPPER_MIN_HZ) {
      sleep_until(now_ns() + IDLE_POLL_NS);
      continue;
    }

    int dir = hz > 0 ? 1 : -1;
    if (dir != cur_dir) {
      gpio_set(&s->dir, dir * s->dir_sign < 0);
      cur_dir = dir;
      sleep_us(STEPPER_DIR_SETUP_US);
    }

    long long period = NS_PER_SEC / abs(hz);
    long long due = last + period;
    long long now = now_ns();
    if (now < due) {
      sleep_until(due - now > RECHECK_NS ? now + RECHECK_NS : due);
      continue;
    }

    gpio_set(&s->step, 1);
    sleep_us(STEPPER_PULSE_US);
    gpio_set(&s->step, 0);
    atomic_fetch_add(&s->steps, dir);

    last = (now - due < period) ? due : now;   // keep cadence; if far behind, don't burst
  }
  gpio_set(&s->step, 0);
  return NULL;
}

int stepper_init(struct stepper *s, const char *step_pin, const char *dir_pin, int dir_sign) {
  memset(s, 0, sizeof *s);
  s->dir_sign = dir_sign < 0 ? -1 : 1;
  atomic_init(&s->hz, 0);
  atomic_init(&s->steps, 0);
  atomic_init(&s->running, 1);

  if (gpio_open(&s->step, step_pin, 0) < 0) return -1;
  if (gpio_open(&s->dir, dir_pin, 0) < 0) { gpio_close(&s->step); return -1; }

  if (pthread_create(&s->thread, NULL, stepper_thread, s) != 0) {
    gpio_close(&s->step);
    gpio_close(&s->dir);
    return -1;
  }
  return 0;
}

void stepper_cleanup(struct stepper *s) {
  atomic_store(&s->hz, 0);
  if (atomic_exchange(&s->running, 0)) pthread_join(s->thread, NULL);
  gpio_close(&s->step);
  gpio_close(&s->dir);
}

void stepper_setSpeed(struct stepper *s, int hz) { atomic_store(&s->hz, hz); }
int  stepper_getSpeed(struct stepper *s)         { return atomic_load(&s->hz); }
long stepper_getSteps(struct stepper *s)         { return atomic_load(&s->steps); }
void stepper_setSteps(struct stepper *s, long n) { atomic_store(&s->steps, n); }
