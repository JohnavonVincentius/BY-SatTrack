#ifndef _JOYSTICK_H_
#define _JOYSTICK_H_

/*
 * Analog 2-axis joystick on the MCP320x ADC.
 * joystick_init() samples the rest position as centre, so leave the stick
 * alone while it runs. Axis values are -1.0 .. +1.0 with a deadband.
 * The ADC (SPI + mcpInit + setVref) must be initialised first.
 */

#include <hal/mcp300x.h>

#define JOYSTICK_DEADBAND_V 0.15f   // +/- volts around centre ignored
#define JOYSTICK_SPAN_V     1.45f   // centre -> full deflection, volts

int   joystick_init(enum mcpChannel x_ch, enum mcpChannel y_ch);
int   joystick_update(void);        // -1 on ADC error (axes read as 0)

float joystick_getX(void);          // -1 .. +1
float joystick_getY(void);
float joystick_getXVolts(void);
float joystick_getYVolts(void);

#endif
