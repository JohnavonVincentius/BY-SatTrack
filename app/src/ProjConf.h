/*
 * Project configuration for the BY-SatTrack rotator: wiring, calibration and
 * tuning shared by the main app (sattrack) and the test programs.
 */
#ifndef _PROJCONF_H_
#define _PROJCONF_H_

#include <hal/devconf.h>   // board device paths; must precede hal/spi.h

/* ---------- 16x02 LCD I2C Interface ----------*/
#define LCD_I2CBUS    I2C1_DEV   // HAT pins 3 (SDA) / 5 (SCL)
#define LCD_I2C_ADDR  0x27       // PCF8574 backpack; 0x3F on PCF8574A ("i2cdetect -y -r 1")

/* ---------- MOTOR CONTROL ---------- */
// Global EN - ACTIVE LOW: set LOW to enable drivers
#define ROT_EN  GPIO4
#define ROT_EN_ACTIVE   0         // level that ENABLES the drivers (A4988/DRV8825/TMC: 0)

// AZ Motor CONF
#define AZ_STP  GPIO12
#define AZ_DIR  GPIO23
#define AZ_DIR_SIGN     (+1)      // flip if +steps turn AZ the wrong way

// Motor full-step angle (deg)
#define MOTOR_STEP_DEG  1.8

// AZ driver microstepping (1 = full, 2 = half, 4 = quarter, ...)
#define AZ_MICROSTEP    16


// EL MOTOR CONF
#define EL_STP  GPIO13
#define EL_DIR  GPIO24
#define EL_DIR_SIGN     (+1)      // flip if +steps lower the dish

// EL driver microstepping (1 = full, 2 = half, 4 = quarter, ...)
#define EL_MICROSTEP    32


/* ---------- MOTION TUNING (output degrees, deg/s, deg/s^2) ---------- */
#define ROT_LOOP_HZ       50          // rotator control loop rate

// Keep the AZ motor under ~3 rev/s so it doesn't stall (10 deg/s = 2.7 rev/s)
#define AZ_MAX_DEG_S      10.0f       // 1/16: 8533 Hz
#define AZ_ACCEL_DEG_S2   20.0f       // speeding up
#define AZ_DECEL_DEG_S2   15.0f       // slowing down / braking
#define AZ_CREEP_DEG_S    0.2f        // minimum speed while closing in on a target
#define AZ_DEADBAND_DEG   0.05f       // "arrived" when within this
#define AZ_RESTART_DEG    0.10f       // once arrived, move again only past this

#define EL_MAX_DEG_S      10.0f       // 1/32: 178 Hz
#define EL_ACCEL_DEG_S2   20.0f
#define EL_DECEL_DEG_S2   15.0f
#define EL_CREEP_DEG_S    0.5f
#define EL_DEADBAND_DEG   0.30f       // pot noise is ~+/-0.1 deg
#define EL_RESTART_DEG    0.60f

/* ---------- AZ RANGE ---------- */
// The rotator turns -180 .. +180 deg from its zero mark (az_zero); it can't
// pass 180, so a target is reached whichever way stays inside the range.
#define AZ_MIN_DEG        (-180.0)
#define AZ_MAX_DEG        180.0

#define AZ_SRC_STEPS      0           // position = step count (open loop)
#define AZ_SRC_ENCODER    1           // position = motor-shaft encoder
#define AZ_POS_SOURCE     AZ_SRC_STEPS   // encoder still drops counts at speed

/* ---------- CALIBRATION ----------
 * All calibration lives here. Read the raw values with the "sensor" command:
 *   AZ: put the dish on its zero mark, "az_zero", turn it to a known angle
 *       (joystick or "jog"), then  deg per step  = angle / az_steps
 *                                  deg per count = angle / az_count
 *   EL: el_volts with the dish level -> EL_CAL_V0, pointing up -> EL_CAL_V90
 */
#define AZ_GEAR_RATIO     96.0        // 96:1 Wolfrom gearbox
#define AZ_DEG_PER_STEP   (MOTOR_STEP_DEG / AZ_MICROSTEP / AZ_GEAR_RATIO)

#define AZ_ENC_PPR        24          // encoder pulses per motor rev (x4 counts in quadrature)
#define AZ_ENC_DIR        (+1)        // -1 if the count goes down when AZ goes up
#define AZ_DEG_PER_COUNT  (AZ_ENC_DIR * 360.0 / (AZ_ENC_PPR * 4 * AZ_GEAR_RATIO))

#define EL_STP_DEG        (MOTOR_STEP_DEG / EL_MICROSTEP)   // no EL gearbox

#define EL_CAL_V0         0.660f      // pot volts at  0 deg
#define EL_CAL_V90        1.760f      // pot volts at 90 deg
#define EL_LIMIT_V        2.518f      // mechanical limit (~158 deg)

/* ---------- EL LIMITS ---------- */
#define EL_SOFT_MIN_DEG   (-5.0f)                // can't drive below (rest reads ~-1 deg)
#define EL_SOFT_MAX_V     (EL_LIMIT_V - 0.05f)   // stop just short of the limit

/* ---------- ENCODER SENSOR ---------- */
#define ENC_PRPH  eqep0

/* ---------- ADC CONFIG ---------- */
#define ADC_BUS "SPIDEV0.0"
#define ADC_VREF          3.3f

#define EL_POT  SINGLE_CH0      // elevation potentiometer

#define JOY_Y   SINGLE_CH1
#define JOY_X   SINGLE_CH2
#define JOY_X_SIGN        (+1)        // flip if AZ moves the wrong way
#define JOY_Y_SIGN        (-1)        // flip if EL moves the wrong way

/* ---------- TRACKING ---------- */
// Ground station (SFU Burnaby), used until the GPS has a fix (see GPS below).
// Longitude +E, altitude above the WGS-84 ellipsoid.
#define OBS_LAT_DEG       49.2781
#define OBS_LON_DEG       (-122.9199)
#define OBS_ALT_M         370.0

#define TRACK_ROTCTLD_PORT   4533         // GPredict rotator (Hamlib rotctld protocol)
// AZ reported to GPredict: 0 = 0..360 with GPredict's rotator "Az type"
// 0 -> 360 (recommended), 1 = -180..+180. GPredict converts what it reads to
// 0..360 internally, so with Az type -180 -> +180 it thinks the dish is off
// target at every negative azimuth and keeps sending targets ahead of the
// satellite. Targets are accepted either way; the rotator maps them into
// AZ_MIN_DEG..AZ_MAX_DEG itself.
#define TRACK_GPREDICT_AZ_180 0
#define TRACK_TLE_FILE       "amateur.txt" // default TLE file (tle/fetch_tle.sh)
#define TRACK_TLE_PERIOD_S   0.5          // onboard SGP4 update period
#define TRACK_MIN_EL_DEG     0.0          // follow the satellite above this elevation
#define TRACK_PASS_SEARCH_H  24.0         // look this far ahead for the next pass
#define TRACK_PREPOS_EL_DEG  0.0          // wait for AOS at (AOS az, this el)

#define PARK_AZ_DEG       0.0
#define PARK_EL_DEG       0.0

/* ---------- UDP CONTROL (Node.js web server) ---------- */
#define UDP_PORT          12345
#define UDP_BIND_ADDR     "0.0.0.0"   // web server on the board; "0.0.0.0" = any host (no auth!)
#define UDP_PUSH_MS       500           // status push period for subscribers
#define UDP_SUB_TIMEOUT_S 30            // subscribers must re-subscribe within this
#define UDP_MAX_SUBS      4

/* ---------- GPS (NMEA on the HAT UART) ---------- */
// With a fix, the GPS sets the ground-station location (replacing OBS_* above)
// and the board clock. Without one, OBS_* and the system clock are used.
#define GPS_UART            UART0_DEV     // hal/devconf.h
#define GPS_BAUD            9600          // most modules (NEO-6M/7M/8M) default to 9600
#define GPS_MIN_SATS        4             // satellites needed to trust the position
#define GPS_MOVE_M          50.0          // re-apply the location when the fix moves more than this
#define GPS_CLOCK_MAX_ERR_S 1.0           // set the board clock when it is off by more than this
#define GPS_CLOCK_CHECK_S   10.0          // how often to compare the clock with GPS time
#define GPS_TIMEOUT_S       3.0           // no NMEA for this long = GPS not responding

#endif
