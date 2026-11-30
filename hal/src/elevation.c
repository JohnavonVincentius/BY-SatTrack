#include <math.h>

#include <hal/elevation.h>

#define ELEVATION_SAMPLES 8

static enum mcpChannel el_ch;
static float cal_v0 = 0.0f;
static float cal_v90 = 1.0f;
static float last_v = NAN;

void elevation_setCal(float v_at_0, float v_at_90) {
  cal_v0 = v_at_0;
  cal_v90 = v_at_90;
}

float elevation_voltsToDeg(float volts) {
  return (volts - cal_v0) * 90.0f / (cal_v90 - cal_v0);
}

int elevation_init(enum mcpChannel channel, float v_at_0, float v_at_90) {
  el_ch = channel;
  elevation_setCal(v_at_0, v_at_90);
  return elevation_update();
}

int elevation_update(void) {
  float sum = 0.0f;
  for (int i = 0; i < ELEVATION_SAMPLES; i++) {
    if (mcpSample(el_ch) < 0) { last_v = NAN; return -1; }
    sum += mcpGetResult();
  }
  last_v = sum / ELEVATION_SAMPLES;
  return 0;
}

float elevation_getVoltage(void) { return last_v; }
float elevation_getAngle(void)   { return elevation_voltsToDeg(last_v); }
