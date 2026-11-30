#include <math.h>

#include <hal/joystick.h>

#define CENTRE_SAMPLES 32

static enum mcpChannel ch_x, ch_y;
static float centre_x, centre_y;
static float volts_x, volts_y;
static float norm_x, norm_y;

static int read_avg(enum mcpChannel ch, int n, float *out) {
  float sum = 0.0f;
  for (int i = 0; i < n; i++) {
    if (mcpSample(ch) < 0) return -1;
    sum += mcpGetResult();
  }
  *out = sum / n;
  return 0;
}

static float normalise(float v, float centre) {
  float d = v - centre;
  if (fabsf(d) < JOYSTICK_DEADBAND_V) return 0.0f;
  float mag = (fabsf(d) - JOYSTICK_DEADBAND_V) / (JOYSTICK_SPAN_V - JOYSTICK_DEADBAND_V);
  if (mag > 1.0f) mag = 1.0f;
  return d > 0 ? mag : -mag;
}

int joystick_init(enum mcpChannel x_ch, enum mcpChannel y_ch) {
  ch_x = x_ch;
  ch_y = y_ch;
  if (read_avg(ch_x, CENTRE_SAMPLES, &centre_x) < 0) return -1;
  if (read_avg(ch_y, CENTRE_SAMPLES, &centre_y) < 0) return -1;
  volts_x = centre_x;
  volts_y = centre_y;
  norm_x = norm_y = 0.0f;
  return 0;
}

int joystick_update(void) {
  if (read_avg(ch_x, 2, &volts_x) < 0 || read_avg(ch_y, 2, &volts_y) < 0) {
    norm_x = norm_y = 0.0f;
    return -1;
  }
  norm_x = normalise(volts_x, centre_x);
  norm_y = normalise(volts_y, centre_y);
  return 0;
}

float joystick_getX(void)      { return norm_x; }
float joystick_getY(void)      { return norm_y; }
float joystick_getXVolts(void) { return volts_x; }
float joystick_getYVolts(void) { return volts_y; }
