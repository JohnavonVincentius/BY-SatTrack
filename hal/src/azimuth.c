#include <stdint.h>

#include <hal/devconf.h>
#include <hal/eqep.h>
#include <hal/azimuth.h>

static double  scale;        // deg per count
static long    last_raw;
static int64_t total_count;

int azimuth_init(double deg_per_count, int *kept) {
    scale = deg_per_count;
    int rc = eqep0_ATTACH(quadrature);
    if (rc < 0) return -1;
    if (kept) *kept = rc;
    last_raw = eqep0_getCount();
    if (last_raw < 0) return -1;
    total_count = (int32_t)(uint32_t)last_raw;     // the hardware counter wraps: signed
    return 0;
}

int azimuth_update(void) {
    long raw = eqep0_getCount();
    if (raw < 0) return -1;

    int32_t delta = (int32_t)((uint32_t)raw - (uint32_t)last_raw);
    last_raw = raw;
    if (delta == 0) return 0;

    total_count += delta;
    return 1;
}

int azimuth_zero(void) {
    if (eqep0_setCount(0) < 0) return -1;
    last_raw = 0;
    total_count = 0;
    return 0;
}

int64_t azimuth_get_count(void) { return total_count; }
double  azimuth_get_deg(void)   { return (double)total_count * scale; }
