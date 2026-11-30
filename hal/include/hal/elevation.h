#ifndef HAL_ELEVATION_H
#define HAL_ELEVATION_H

/*
 * Elevation from the potentiometer on the MCP320x ADC.
 * Two-point linear calibration: volts at 0 deg and at 90 deg.
 * The ADC (SPI + mcpInit + setVref) must be initialised first.
 */

#include <hal/mcp300x.h>

int   elevation_init(enum mcpChannel channel, float v_at_0, float v_at_90);
int   elevation_update(void);            // samples the pot; -1 on ADC error

void  elevation_setCal(float v_at_0, float v_at_90);
float elevation_voltsToDeg(float volts);

float elevation_getVoltage(void);        // last averaged reading
float elevation_getAngle(void);          // degrees

#endif
