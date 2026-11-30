/*
 * rotator_test - manual joystick control + position readout for the rotator.
 *
 *   AZ : quadrature encoder on the AZ motor shaft      (hal/azimuth)
 *   EL : potentiometer on the MCP320x ADC              (hal/elevation)
 *   JOY: X -> azimuth speed, Y -> elevation speed      (hal/joystick)
 *   Motors: microstepped STEP/DIR drivers, AZ via 96:1 (hal/stepper, hal/gpio)
 *          (AZ 1/16, EL 1/32 - set in ProjConf.h)
 *   LCD: 16x2 I2C display (PCF8574 backpack)            (hal/lcd)
 *          AZ 123.4 EL 45.0      <- dish angles, deg
 *          +10.0 -2.5 HI~        <- AZ / EL speed deg/s, EL limit state
 *
 * Usage:   sudo ./rotator_test          (sudo only for real-time priority)
 *          Leave the joystick centred at start-up (centre is sampled).
 *          Ctrl+C stops the motors and disables the drivers.
 *
 * The LCD is optional: if it isn't found the test still runs (console only).
 *
 * EL calibration: the status line shows the raw pot voltage. Park the dish at
 * two known angles, note the voltages, and update EL_CAL_* in ProjConf.h.
 */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <time.h>

#include "../src/ProjConf.h"   // wiring, calibration, tuning (includes hal/devconf.h, needed before spi.h)
#include <hal/azimuth.h>
#include <hal/elevation.h>
#include <hal/gpio.h>
#include <hal/joystick.h>
#include <hal/lcd.h>
#include <hal/mcp300x.h>
#include <hal/spi.h>
#include <hal/stepper.h>

/* Speeds, accel, EL calibration, soft limits, joystick / motor direction
 * signs and driver enable polarity all come from ProjConf.h, shared with
 * the main app (sattrack). */
#define LOOP_HZ           ROT_LOOP_HZ
#define DISPLAY_DIV       5           // print / update LCD every N loops (10 Hz)

/* EL braking near the soft limits: speed is capped at sqrt(2*decel*distance)
 * so the dish eases into the limit instead of slamming to a stop. */
#define EL_LIMIT_BRAKE_DEG_S2  EL_DECEL_DEG_S2
#define EL_LIMIT_CREEP_DEG_S   EL_CREEP_DEG_S   // minimum speed until the limit is reached

/* ---------- helpers ---------- */
#define STR_(x) #x
#define STR(x)  STR_(x)
#define NS_PER_SEC 1000000000LL

static volatile sig_atomic_t running = 1;
static void on_sigint(int s) { (void)s; running = 0; }

static long long now_ns(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec * NS_PER_SEC + t.tv_nsec;
}

static void sleep_until_ns(long long ns) {
  struct timespec t = { ns / NS_PER_SEC, ns % NS_PER_SEC };
  while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, NULL) == EINTR && running) {}
}

/* Move cur toward target: 'accel' while speeding up, 'decel' while slowing
 * down or reversing (reversal first decelerates through zero). deg/s, dt in s. */
static float ramp(float cur, float target, float accel, float decel, float dt) {
  int slowing = (cur > 0 && target < cur) || (cur < 0 && target > cur);
  float step = (slowing ? decel : accel) * dt;
  if (target > cur + step) target = cur + step;
  if (target < cur - step) target = cur - step;
  if (slowing && cur * target < 0) target = 0;    // stop at zero before reversing
  return target;
}

/* Cap speed so we can brake to rest within 'dist' degrees. */
static float brake_cap(float dist, float decel, float creep) {
  if (dist <= 0) return 0;
  float v = sqrtf(2.0f * decel * dist);
  return v < creep ? creep : v;
}

static int to_hz(float deg_s, double deg_per_step) {
  return (int)lroundf(deg_s / (float)deg_per_step);
}

/* ---------- main ---------- */
int main(void) {
  signal(SIGINT, on_sigint);
  signal(SIGTERM, on_sigint);

  /* ADC + sensors */
  if (spi0_0_INIT() < 0) return 1;
  mcpInit(ADC_SPIDEV0_0);
  setVref(ADC_VREF);

  if (azimuth_init(AZ_DEG_PER_COUNT, NULL) < 0) { fprintf(stderr, "azimuth_init failed\n"); return 1; }
  if (elevation_init(EL_POT, EL_CAL_V0, EL_CAL_V90) < 0) {
    fprintf(stderr, "elevation_init failed\n"); return 1;
  }
  if (joystick_init(JOY_X, JOY_Y) < 0) { fprintf(stderr, "joystick_init failed\n"); return 1; }

  /* display (non-fatal) */
  int lcd_ok = lcd_init(LCD_I2CBUS, LCD_I2C_ADDR) == 0;
  if (lcd_ok) {
    lcd_setLine(0, "Rotator test");
    lcd_setLine(1, "Starting...");
  } else {
    fprintf(stderr, "LCD not found on %s @0x%02x - console only\n", LCD_I2CBUS, LCD_I2C_ADDR);
  }

  /* drivers */
  struct gpio_out en;
  struct stepper az, el;
  if (gpio_open(&en, STR(ROT_EN), !ROT_EN_ACTIVE) < 0) return 1;   // start disabled
  if (stepper_init(&az, STR(AZ_STP), STR(AZ_DIR), AZ_DIR_SIGN) < 0) return 1;
  if (stepper_init(&el, STR(EL_STP), STR(EL_DIR), EL_DIR_SIGN) < 0) return 1;
  gpio_set(&en, ROT_EN_ACTIVE);

  printf("Joystick centre: X=%.3fV Y=%.3fV\n", joystick_getXVolts(), joystick_getYVolts());
  printf("Microstep AZ 1/%d, EL 1/%d | max step rate: AZ %d Hz, EL %d Hz\n",
         AZ_MICROSTEP, EL_MICROSTEP,
         to_hz(AZ_MAX_DEG_S, AZ_DEG_PER_STEP), to_hz(EL_MAX_DEG_S, EL_STP_DEG));
  printf("EL limit %.3fV = %.1f deg\n", EL_LIMIT_V, elevation_voltsToDeg(EL_LIMIT_V));
  printf("Running. Ctrl+C to stop.\n\n");

  const float dt = 1.0f / LOOP_HZ;
  const float el_max_deg = elevation_voltsToDeg(EL_SOFT_MAX_V);
  float az_spd = 0, el_spd = 0;      // current commanded speed, deg/s
  long long next = now_ns();
  unsigned loops = 0;

  while (running) {
    /* sensors */
    azimuth_update();
    int el_ok = elevation_update() == 0;
    joystick_update();

    float el_v   = elevation_getVoltage();
    float el_deg = elevation_getAngle();

    /* joystick -> target speed (deg/s) */
    float az_tgt = JOY_X_SIGN * joystick_getX() * AZ_MAX_DEG_S;
    float el_tgt = JOY_Y_SIGN * joystick_getY() * EL_MAX_DEG_S;

    /* EL soft limits: brake smoothly as the limit approaches */
    const char *lim = "";
    const char *tag = "";                               // short form for the LCD
    int capped = 0;
    if (!el_ok) {
      el_tgt = 0; el_spd = 0; lim = " POT?"; tag = "POT?"; // no position: hard stop
    } else if (el_tgt > 0) {
      float cap = brake_cap(el_max_deg - el_deg, EL_LIMIT_BRAKE_DEG_S2, EL_LIMIT_CREEP_DEG_S);
      if (el_tgt > cap) {
        el_tgt = cap; capped = 1;
        lim = cap > 0 ? " EL-HI~" : " EL-MAX";
        tag = cap > 0 ? "HI~" : "MAX";
      }
      if (cap == 0) el_spd = 0;                         // at the limit: stop now
    } else if (el_tgt < 0) {
      float cap = brake_cap(el_deg - EL_SOFT_MIN_DEG, EL_LIMIT_BRAKE_DEG_S2, EL_LIMIT_CREEP_DEG_S);
      if (-el_tgt > cap) {
        el_tgt = -cap; capped = 1;
        lim = cap > 0 ? " EL-LO~" : " EL-MIN";
        tag = cap > 0 ? "LO~" : "MIN";
      }
      if (cap == 0) el_spd = 0;
    }

    /* the brake cap is applied directly (it already follows the decel
     * curve); the joystick target goes through accel / decel ramping */
    az_spd = ramp(az_spd, az_tgt, AZ_ACCEL_DEG_S2, AZ_DECEL_DEG_S2, dt);
    el_spd = ramp(el_spd, el_tgt, EL_ACCEL_DEG_S2, EL_DECEL_DEG_S2, dt);
    if (capped && fabsf(el_spd) > fabsf(el_tgt)) el_spd = el_tgt;

    int az_hz = to_hz(az_spd, AZ_DEG_PER_STEP);
    int el_hz = to_hz(el_spd, EL_STP_DEG);
    stepper_setSpeed(&az, az_hz);
    stepper_setSpeed(&el, el_hz);

    if (loops++ % DISPLAY_DIV == 0) {
      double az_step_deg = stepper_getSteps(&az) * (AZ_DEG_PER_STEP);
      printf("\rAZ %6.2f deg (enc %7lld, step-est %+8.2f) | EL %6.1f deg (%5.3fV) | "
             "JOY X %4.2fV Y %4.2fV | f AZ %+5d EL %+4d%-7s",
             azimuth_get_deg(), (long long)azimuth_get_count(), az_step_deg,
             el_deg, el_v, joystick_getXVolts(), joystick_getYVolts(),
             az_hz, el_hz, lim);
      fflush(stdout);

      if (lcd_ok) {
        char line[32];
        snprintf(line, sizeof line, "AZ%6.1f EL%5.1f", azimuth_get_deg(), el_deg);
        lcd_setLine(0, line);
        snprintf(line, sizeof line, "%+5.1f %+5.1f %s", az_spd, el_spd, tag);
        lcd_setLine(1, line);
      }
    }

    next += NS_PER_SEC / LOOP_HZ;
    sleep_until_ns(next);
  }

  /* shutdown */
  long az_steps = stepper_getSteps(&az);
  long el_steps = stepper_getSteps(&el);
  stepper_cleanup(&az);
  stepper_cleanup(&el);
  gpio_set(&en, !ROT_EN_ACTIVE);
  gpio_close(&en);
  spiEnd(NULL);

  if (lcd_ok) {
    lcd_setLine(0, "Rotator stopped");
    lcd_setLine(1, "Drivers off");
    lcd_cleanup();
  }

  printf("\nStopped. AZ steps=%ld EL steps=%ld\n", az_steps, el_steps);
  return 0;
}
