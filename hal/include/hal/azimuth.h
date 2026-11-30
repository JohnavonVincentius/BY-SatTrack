#ifndef HAL_AZIMUTH_H
#define HAL_AZIMUTH_H

/*
 * Azimuth quadrature encoder (motor shaft) on eQEP0.
 *
 * The eQEP hardware keeps counting while the program is not running, so the
 * count survives a program / service restart; only a board reset clears it.
 * azimuth_zero() sets it to 0 ("the dish is at its zero mark").
 *
 * The scale (dish degrees per count, sign = direction) is the caller's
 * calibration, passed to azimuth_init().
 */

#include <stdint.h>

/* Attach to eQEP0. *kept = 1 if it was already counting (program restart:
 * the count is carried over), 0 if it was just configured and zeroed. */
int     azimuth_init(double deg_per_count, int *kept);
int     azimuth_update(void);          // read the hardware; -1 on error, 1 if it moved
int     azimuth_zero(void);            // count = 0, in hardware too

int64_t azimuth_get_count(void);       // signed count (since the last zero)
double  azimuth_get_deg(void);         // count * deg_per_count (not wrapped)

#endif
