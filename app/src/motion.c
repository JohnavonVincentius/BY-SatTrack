#include <string.h>

#include "motion.h"

/* Move cur toward target: 'accel' while speeding up, 'decel' while slowing
 * down or reversing (reversal first decelerates through zero). */
static float ramp(float cur, float target, float accel, float decel, float dt) {
  int slowing = (cur > 0 && target < cur) || (cur < 0 && target > cur);
  float step = (slowing ? decel : accel) * dt;
  if (target > cur + step) target = cur + step;
  if (target < cur - step) target = cur - step;
  if (slowing && cur * target < 0) target = 0;    // stop at zero before reversing
  return target;
}

/* Highest speed that can still brake to rest within 'dist' degrees. */
static float brake_cap(double dist, float decel, float creep) {
  if (dist <= 0) return 0;
  float v = sqrtf(2.0f * decel * (float)dist);
  return v < creep ? creep : v;
}

void motion_init(struct motion *m)                  { memset(m, 0, sizeof *m); m->mode = MOTION_STOP; }
void motion_stop(struct motion *m)                  { m->mode = MOTION_STOP; }
void motion_setVelocity(struct motion *m, float v)  { m->mode = MOTION_VELOCITY; m->vel_cmd = v; }

void motion_setTarget(struct motion *m, double deg) {
  if (m->mode != MOTION_POSITION || fabs(deg - m->target) > 1e-9) m->settled = 0;
  m->mode = MOTION_POSITION;
  m->target = deg;
}

float motion_update(struct motion *m, const struct motion_params *p,
                    double pos, double lo, double hi, float dt) {
  float tgt = 0;
  float pos_cap = INFINITY;   // position mode: brake curve toward the target
  double err = 0;

  switch (m->mode) {
  case MOTION_VELOCITY:
    tgt = fmaxf(-p->max_speed, fminf(p->max_speed, m->vel_cmd));
    break;

  case MOTION_POSITION:
    err = m->target - pos;
    if (fabs(err) <= (m->settled ? p->restart_band : p->deadband)) {
      if (fabsf(m->speed) <= p->creep) m->settled = 1;
    } else {
      m->settled = 0;
      pos_cap = brake_cap(fabs(err), p->decel, p->creep);
      float v = fminf(p->max_speed, pos_cap);
      tgt = err > 0 ? v : -v;
    }
    break;

  case MOTION_STOP:
  default:
    break;
  }

  /* soft limits: never command more than we can brake from before the limit */
  float cap_hi = brake_cap(hi - pos, p->decel, p->creep);
  float cap_lo = brake_cap(pos - lo, p->decel, p->creep);
  m->limit = 0;
  if (tgt >  cap_hi) { tgt =  cap_hi; m->limit = +1; }
  if (tgt < -cap_lo) { tgt = -cap_lo; m->limit = -1; }

  m->speed = ramp(m->speed, tgt, p->accel, p->decel, dt);

  /* brake curves are applied directly - they already follow 'decel' */
  if (err > 0 && m->speed >  pos_cap) m->speed =  pos_cap;
  if (err < 0 && m->speed < -pos_cap) m->speed = -pos_cap;
  if (m->speed >  cap_hi) { m->speed =  cap_hi; m->limit = +1; }
  if (m->speed < -cap_lo) { m->speed = -cap_lo; m->limit = -1; }
  if (m->mode == MOTION_POSITION && m->settled) m->speed = 0;

  return m->speed;
}
