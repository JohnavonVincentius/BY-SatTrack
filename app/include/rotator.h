#ifndef _ROTATOR_H_
#define _ROTATOR_H_

/*
 * Rotator: owns the AZ axis (stepper + encoder), the EL axis (stepper + pot),
 * the ADC, the joystick and the driver enable pin, and runs the control loop
 * for both axes in its own thread at ROT_LOOP_HZ (all in rotator.c).
 *
 * AZ is the rotator angle from its zero mark, AZ_MIN_DEG .. AZ_MAX_DEG
 * (-180 .. +180). The zero is "step count = encoder count = 0" (rotator_zeroAz).
 * The eQEP hardware keeps its count across program restarts, so AZ is picked
 * up from the encoder at start-up; after a board reset it starts at 0.
 * All calibration is in ProjConf.h.
 *
 * All functions below are thread-safe: track.c, udp.c and main.c call them.
 * Commands are picked up on the next control tick.
 *
 * Modes:
 *   ROT_HOLD    brake to rest and hold position
 *   ROT_MANUAL  joystick drives AZ / EL speed
 *   ROT_AUTO    go to / follow the target (rotator_setTarget, rotator_jog)
 */

enum rot_mode { ROT_HOLD, ROT_MANUAL, ROT_AUTO };

struct rot_status {
  enum rot_mode mode;
  double az, el;              // deg (az AZ_MIN_DEG..AZ_MAX_DEG)
  double tgt_az, tgt_el;      // target (ROT_AUTO), deg
  float  az_speed, el_speed;  // deg/s
  int    at_target;           // ROT_AUTO: both axes arrived
  int    az_limit, el_limit;  // -1 / 0 / +1 braking at a limit
  int    el_fault;            // EL pot read failed

  /* raw sensors ("sensor" command) */
  long      az_steps, el_steps;
  long long az_count;         // encoder count since the last zero
  int       az_enc_ok;
  double    az_enc_deg;       // az_count * AZ_DEG_PER_COUNT
  float     el_volts;
  int       joy_ok;
  float     joy_x, joy_y;     // -1..1
  float     joy_x_v, joy_y_v; // volts
};

int  rotator_init(void);        // hardware init; 0 on success
int  rotator_start(void);       // start the control thread
void rotator_shutdown(void);    // brake to rest, stop the thread, disable drivers

void rotator_setMode(enum rot_mode mode);
void rotator_setTarget(double az, double el);  // az 0..360 or -180..180; switches to ROT_AUTO
void rotator_jog(double daz, double del);      // move the target by daz / del deg (ROT_AUTO)
void rotator_hold(void);                       // = setMode(ROT_HOLD)
void rotator_zeroAz(void);                     // hold, and once AZ is at rest call it 0

void        rotator_getStatus(struct rot_status *out);
const char *rotator_modeName(enum rot_mode mode);

#endif
