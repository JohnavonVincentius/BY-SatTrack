#ifndef _STEPPER_H_
#define _STEPPER_H_

/*
 * Velocity-mode STEP/DIR stepper driver. Each stepper runs its own pulse
 * thread; set a signed step rate and it keeps stepping until changed.
 * (For a fixed number of pulses on STEPPER0, see hal/stepgen.h.)
 */

#include <pthread.h>
#include <stdatomic.h>

#include <hal/gpio.h>

#define STEPPER_PULSE_US      5    // STEP high time
#define STEPPER_DIR_SETUP_US  5    // DIR change -> first STEP
#define STEPPER_MIN_HZ        1    // |hz| below this = stopped
#define STEPPER_RT_PRIORITY   80   // SCHED_FIFO if running as root

struct stepper {
  struct gpio_out step;
  struct gpio_out dir;
  int dir_sign;          // +1 / -1: flips which DIR level is "positive"
  atomic_int  hz;        // signed step rate
  atomic_long steps;     // signed step count
  atomic_int  running;
  pthread_t   thread;
};

/* step_pin / dir_pin are GPIO line names, e.g. "GPIO12" */
int  stepper_init(struct stepper *s, const char *step_pin, const char *dir_pin, int dir_sign);
void stepper_cleanup(struct stepper *s);   // stops the thread and releases pins

void stepper_setSpeed(struct stepper *s, int hz);   // signed steps/s, 0 = stop
int  stepper_getSpeed(struct stepper *s);
long stepper_getSteps(struct stepper *s);
void stepper_setSteps(struct stepper *s, long steps);

#endif
