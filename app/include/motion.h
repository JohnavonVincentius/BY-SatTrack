#ifndef _MOTION_H_
#define _MOTION_H_

/*
 * Single-axis motion profile shared by the AZ and EL axes.
 *
 * Each control tick, motion_update() turns the axis mode (stop / velocity /
 * position) and the measured position into a speed command in deg/s:
 *   - accel / decel ramping (reversal decelerates through zero first)
 *   - position mode brakes along sqrt(2*decel*distance) and lands on the target
 *     with a deadband + restart band (no hunting on a noisy sensor)
 *   - soft limits [lo, hi] brake the axis to rest before it reaches them
 */

#include <math.h>

enum motion_mode { MOTION_STOP, MOTION_VELOCITY, MOTION_POSITION };

struct motion_params {
  float max_speed;    // deg/s
  float accel;        // deg/s^2, speeding up
  float decel;        // deg/s^2, slowing down / braking
  float creep;        // deg/s, minimum speed while approaching a target or limit
  float deadband;     // deg, position mode: arrived when |error| <= this
  float restart_band; // deg, once arrived: move again only when |error| > this
};

struct motion {
  enum motion_mode mode;
  double target;      // position mode target, deg
  float  vel_cmd;     // velocity mode command, deg/s
  float  speed;       // current speed command, deg/s
  int    settled;     // position mode: at target
  int    limit;       // -1 / +1 while braking for (or at) the lo / hi limit
};

void  motion_init(struct motion *m);
void  motion_stop(struct motion *m);
void  motion_setVelocity(struct motion *m, float deg_s);
void  motion_setTarget(struct motion *m, double deg);
float motion_update(struct motion *m, const struct motion_params *p,
                    double pos, double lo, double hi, float dt);

/* helpers */
static inline double wrap360(double d) { d = fmod(d, 360.0); return d < 0 ? d + 360.0 : d; }
static inline double wrap180(double d) { d = wrap360(d); return d >= 180.0 ? d - 360.0 : d; }
static inline int    deg_s_to_hz(float deg_s, double deg_per_step) {
  return (int)lround(deg_s / deg_per_step);
}

#endif
