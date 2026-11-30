/*
 * Rotator: the AZ and EL axes, the joystick and the driver enable pin, run by
 * one control thread at ROT_LOOP_HZ. See rotator.h for the public API.
 *
 *   AZ axis  stepper (96:1 gearbox) + motor-shaft encoder (<hal/azimuth.h>).
 *            AZ = steps * AZ_DEG_PER_STEP (or count * AZ_DEG_PER_COUNT, see
 *            AZ_POS_SOURCE), limited to AZ_MIN_DEG .. AZ_MAX_DEG.
 *   EL axis  stepper + potentiometer (<hal/elevation.h>), absolute position.
 *            Soft limits EL_SOFT_MIN_DEG .. EL_SOFT_MAX_V. If the pot can't be
 *            read the axis stops and el_fault is reported.
 *
 * The az_* / el_* functions below are private to the control thread (not
 * thread-safe). Other threads go through the cmd struct and the status copy.
 */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "ProjConf.h"     // includes hal/devconf.h (needed before hal/spi.h)
#include <hal/azimuth.h>
#include <hal/elevation.h>
#include <hal/gpio.h>
#include <hal/joystick.h>
#include <hal/mcp300x.h>
#include <hal/spi.h>
#include <hal/stepper.h>

#include "motion.h"
#include "rotator.h"

#define STR_(x) #x
#define STR(x)  STR_(x)

/* ======================= azimuth axis ======================= */
static const struct motion_params az_params = {
  .max_speed = AZ_MAX_DEG_S, .accel = AZ_ACCEL_DEG_S2, .decel = AZ_DECEL_DEG_S2,
  .creep = AZ_CREEP_DEG_S, .deadband = AZ_DEADBAND_DEG, .restart_band = AZ_RESTART_DEG,
};

static struct {
  struct stepper stp;
  struct motion  mot;
  int    enc_ok;
  double pos;             // deg from the zero mark
} az;

static double az_stepDeg(void)  { return (double)stepper_getSteps(&az.stp) * AZ_DEG_PER_STEP; }
static double az_countDeg(void) { return az.enc_ok ? azimuth_get_deg() : 0.0; }
static double az_sourceDeg(void) {
#if AZ_POS_SOURCE == AZ_SRC_ENCODER
  return az_countDeg();
#else
  return az_stepDeg();
#endif
}

static int az_init(void) {
  int kept = 0;
  az.enc_ok = azimuth_init(AZ_DEG_PER_COUNT, &kept) == 0;
  if (!az.enc_ok) {
#if AZ_POS_SOURCE == AZ_SRC_ENCODER
    fprintf(stderr, "az: encoder init failed\n");
    return -1;
#else
    fprintf(stderr, "az: encoder init failed - continuing on step count only\n");
#endif
  }
  if (stepper_init(&az.stp, STR(AZ_STP), STR(AZ_DIR), AZ_DIR_SIGN) < 0) {
    fprintf(stderr, "az: stepper init failed\n");
    return -1;
  }
  motion_init(&az.mot);

  /* program restart: the eQEP count is still valid, carry it over to the steps */
  if (kept) stepper_setSteps(&az.stp, lround(az_countDeg() / AZ_DEG_PER_STEP));
  az.pos = az_sourceDeg();
  printf("AZ %.2f deg (%s)\n", az.pos,
         kept ? "from the encoder count" : "board start: put the dish on its zero mark or use az_zero");
  return 0;
}

static void az_cleanup(void) {
  stepper_setSpeed(&az.stp, 0);
  stepper_cleanup(&az.stp);
}

/* one control tick: sensors -> motion -> step rate */
static void az_update(float dt) {
  if (az.enc_ok) azimuth_update();
  az.pos = az_sourceDeg();
  float spd = motion_update(&az.mot, &az_params, az.pos, AZ_MIN_DEG, AZ_MAX_DEG, dt);
  stepper_setSpeed(&az.stp, deg_s_to_hz(spd, AZ_DEG_PER_STEP));
}

/* Compass azimuth -> rotator angle inside AZ_MIN_DEG..AZ_MAX_DEG. Nearest way
 * round if both fit (e.g. 180 = -180), otherwise the one that fits. */
static void az_setTarget(double deg) {
  double t = az.pos + wrap180(deg - az.pos);
  if (t > AZ_MAX_DEG) t -= 360.0;
  if (t < AZ_MIN_DEG) t += 360.0;
  motion_setTarget(&az.mot, t);
}

/* Rotator angle (no wrapping), clamped to the range */
static void az_setAngle(double deg) {
  motion_setTarget(&az.mot, fmax(AZ_MIN_DEG, fmin(AZ_MAX_DEG, deg)));
}

static void az_zero(void) {
  stepper_setSteps(&az.stp, 0);
  if (az.enc_ok && azimuth_zero() < 0) fprintf(stderr, "az: encoder zero failed\n");
  az.pos = 0;
  motion_stop(&az.mot);
  az.mot.target = 0;
}

/* ======================= elevation axis ======================= */
static const struct motion_params el_params = {
  .max_speed = EL_MAX_DEG_S, .accel = EL_ACCEL_DEG_S2, .decel = EL_DECEL_DEG_S2,
  .creep = EL_CREEP_DEG_S, .deadband = EL_DEADBAND_DEG, .restart_band = EL_RESTART_DEG,
};

static struct {
  struct stepper stp;
  struct motion  mot;
  double pos;             // deg, from the pot
  double lo, hi;          // soft limits, deg
  int    fault;           // pot read failed: axis stopped
} el;

static int el_init(void) {     // the ADC must already be initialised
  if (elevation_init(EL_POT, EL_CAL_V0, EL_CAL_V90) < 0) {
    fprintf(stderr, "el: pot read failed\n");
    return -1;
  }
  if (stepper_init(&el.stp, STR(EL_STP), STR(EL_DIR), EL_DIR_SIGN) < 0) {
    fprintf(stderr, "el: stepper init failed\n");
    return -1;
  }
  motion_init(&el.mot);
  el.lo = EL_SOFT_MIN_DEG;
  el.hi = elevation_voltsToDeg(EL_SOFT_MAX_V);
  el.pos = elevation_getAngle();
  return 0;
}

static void el_cleanup(void) {
  stepper_setSpeed(&el.stp, 0);
  stepper_cleanup(&el.stp);
}

static void el_update(float dt) {
  el.fault = elevation_update() != 0;
  if (el.fault) {                   // no position: hard stop
    el.mot.speed = 0;
    stepper_setSpeed(&el.stp, 0);
    return;
  }
  el.pos = elevation_getAngle();
  float spd = motion_update(&el.mot, &el_params, el.pos, el.lo, el.hi, dt);
  stepper_setSpeed(&el.stp, deg_s_to_hz(spd, EL_STP_DEG));
}

static void el_setTarget(double deg) {          // clamped to the soft limits
  motion_setTarget(&el.mot, fmax(el.lo, fmin(el.hi, deg)));
}

static int axes_atTarget(void) {
  return az.mot.mode == MOTION_POSITION && az.mot.settled &&
         el.mot.mode == MOTION_POSITION && el.mot.settled;
}
static void axes_stop(void) { motion_stop(&az.mot); motion_stop(&el.mot); }

/* ======================= rotator ======================= */
#define NS_PER_SEC 1000000000LL
#define SHUTDOWN_BRAKE_S 3        // max time to brake to rest on shutdown

static pthread_t       thread;
static atomic_int      running;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

static struct gpio_out en;
static int en_ok, az_ok, el_ok, joy_ok;

/* ---- shared with other threads (guarded by lock) ---- */
static struct {
  enum rot_mode mode;
  int    new_target;
  double az, el;
  int    jog;
  double jog_az, jog_el;
  int    zero;
} cmd = { .mode = ROT_HOLD };

static struct rot_status status;

/* ---------- timing ---------- */
static long long now_ns(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec * NS_PER_SEC + t.tv_nsec;
}

static void sleep_until_ns(long long ns) {
  struct timespec t = { ns / NS_PER_SEC, ns % NS_PER_SEC };
  while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, NULL) == EINTR) {}
}

/* ---------- control loop ---------- */
static void publish(enum rot_mode mode) {
  struct rot_status s = {
    .mode = mode,
    .az = az.pos, .el = el.pos,
    .tgt_az = az.mot.target, .tgt_el = el.mot.target,
    .az_speed = az.mot.speed, .el_speed = el.mot.speed,
    .at_target = mode == ROT_AUTO && axes_atTarget(),
    .az_limit = az.mot.limit, .el_limit = el.mot.limit, .el_fault = el.fault,
    .az_steps = stepper_getSteps(&az.stp), .el_steps = stepper_getSteps(&el.stp),
    .az_count = az.enc_ok ? (long long)azimuth_get_count() : 0,
    .az_enc_ok = az.enc_ok, .az_enc_deg = az_countDeg(),
    .el_volts = elevation_getVoltage(),
    .joy_ok = joy_ok,
    .joy_x = joy_ok ? joystick_getX() : 0, .joy_y = joy_ok ? joystick_getY() : 0,
    .joy_x_v = joy_ok ? joystick_getXVolts() : 0, .joy_y_v = joy_ok ? joystick_getYVolts() : 0,
  };
  pthread_mutex_lock(&lock);
  status = s;
  pthread_mutex_unlock(&lock);
}

static void *rotator_thread(void *arg) {
  (void)arg;
  const float dt = 1.0f / ROT_LOOP_HZ;
  enum rot_mode mode = ROT_HOLD;
  long long next = now_ns();

  axes_stop();

  while (atomic_load(&running)) {
    /* take commands */
    pthread_mutex_lock(&lock);
    enum rot_mode new_mode = cmd.mode;
    int new_target = cmd.new_target, jog = cmd.jog;
    double c_az = cmd.az, c_el = cmd.el, jog_az = cmd.jog_az, jog_el = cmd.jog_el;
    int zero = cmd.zero && az.mot.speed == 0;      // zero once AZ has braked to rest
    cmd.new_target = cmd.jog = 0;
    if (zero) cmd.zero = 0;
    pthread_mutex_unlock(&lock);

    if (zero) az_zero();

    /* jog: relative to the current target if already going somewhere */
    if (jog) {
      int moving_to = mode == ROT_AUTO;
      double baz = moving_to ? az.mot.target : az.pos;
      double bel = moving_to ? el.mot.target : el.pos;
      az_setAngle(baz + jog_az);
      el_setTarget(bel + jog_el);
    }

    if (new_mode != mode) {
      mode = new_mode;
      if (mode != ROT_AUTO) axes_stop();
      else if (!new_target && !jog) {        // no target yet: stay put
        az_setAngle(az.pos);
        el_setTarget(el.pos);
      }
    }

    switch (mode) {
    case ROT_MANUAL:
      if (joy_ok && joystick_update() == 0) {
        motion_setVelocity(&az.mot, JOY_X_SIGN * joystick_getX() * AZ_MAX_DEG_S);
        motion_setVelocity(&el.mot, JOY_Y_SIGN * joystick_getY() * EL_MAX_DEG_S);
      } else {
        axes_stop();
      }
      break;
    case ROT_AUTO:
      if (new_target) {
        az_setTarget(c_az);
        el_setTarget(c_el);
      }
      break;
    case ROT_HOLD:
    default:
      if (joy_ok) joystick_update();          // keep the sensor readout live
      break;
    }

    az_update(dt);
    el_update(dt);
    publish(mode);

    next += NS_PER_SEC / ROT_LOOP_HZ;
    sleep_until_ns(next);
  }

  /* brake to rest before the steppers are released */
  axes_stop();
  for (int i = 0; i < SHUTDOWN_BRAKE_S * ROT_LOOP_HZ; i++) {
    az_update(dt);
    el_update(dt);
    if (az.mot.speed == 0 && el.mot.speed == 0) break;
    next += NS_PER_SEC / ROT_LOOP_HZ;
    sleep_until_ns(next);
  }
  publish(ROT_HOLD);
  return NULL;
}

/* ---------- public API ---------- */
int rotator_init(void) {
  if (spi0_0_INIT() < 0) { fprintf(stderr, "rotator: SPI init failed\n"); return -1; }
  mcpInit(ADC_SPIDEV0_0);
  setVref(ADC_VREF);

  /* drivers stay disabled until both steppers are set up */
  if (gpio_open(&en, STR(ROT_EN), !ROT_EN_ACTIVE) < 0) goto fail;
  en_ok = 1;
  if (el_init() < 0) goto fail;
  el_ok = 1;
  if (az_init() < 0) goto fail;
  az_ok = 1;

  joy_ok = joystick_init(JOY_X, JOY_Y) == 0;   // leave the stick centred at start-up
  if (!joy_ok) fprintf(stderr, "rotator: joystick init failed - manual mode disabled\n");

  gpio_set(&en, ROT_EN_ACTIVE);
  motion_setTarget(&az.mot, az.pos);           // reported target until the first command
  motion_setTarget(&el.mot, el.pos);
  axes_stop();
  publish(ROT_HOLD);
  return 0;

fail:
  rotator_shutdown();
  return -1;
}

int rotator_start(void) {
  atomic_store(&running, 1);
  if (pthread_create(&thread, NULL, rotator_thread, NULL) != 0) {
    atomic_store(&running, 0);
    return -1;
  }
  return 0;
}

void rotator_shutdown(void) {
  if (atomic_exchange(&running, 0)) pthread_join(thread, NULL);
  if (en_ok) gpio_set(&en, !ROT_EN_ACTIVE);
  if (az_ok) az_cleanup();
  if (el_ok) el_cleanup();
  if (en_ok) gpio_close(&en);
  az_ok = el_ok = en_ok = 0;
  spiEnd(NULL);
}

void rotator_setMode(enum rot_mode mode) {
  pthread_mutex_lock(&lock);
  if (mode != ROT_HOLD) cmd.zero = 0;
  cmd.mode = mode;
  pthread_mutex_unlock(&lock);
}

void rotator_setTarget(double az_deg, double el_deg) {
  pthread_mutex_lock(&lock);
  cmd.zero = 0;                  // a new target cancels a pending zero
  cmd.mode = ROT_AUTO;
  cmd.az = az_deg;
  cmd.el = el_deg;
  cmd.new_target = 1;
  pthread_mutex_unlock(&lock);
}

void rotator_jog(double daz, double del) {
  pthread_mutex_lock(&lock);
  if (cmd.jog) { cmd.jog_az += daz; cmd.jog_el += del; }   // several before the next tick
  else         { cmd.jog_az  = daz; cmd.jog_el  = del; }
  cmd.jog = 1;
  cmd.new_target = cmd.zero = 0;
  cmd.mode = ROT_AUTO;
  pthread_mutex_unlock(&lock);
}

void rotator_hold(void) { rotator_setMode(ROT_HOLD); }

void rotator_zeroAz(void) {
  pthread_mutex_lock(&lock);
  cmd.zero = 1;                  // applied once AZ is at rest (HOLD brakes it)
  cmd.jog = cmd.new_target = 0;
  cmd.mode = ROT_HOLD;
  pthread_mutex_unlock(&lock);
}

void rotator_getStatus(struct rot_status *out) {
  pthread_mutex_lock(&lock);
  *out = status;
  pthread_mutex_unlock(&lock);
}

const char *rotator_modeName(enum rot_mode mode) {
  switch (mode) {
  case ROT_MANUAL: return "manual";
  case ROT_AUTO:   return "auto";
  case ROT_HOLD:
  default:         return "hold";
  }
}
