/*
 * test_azimuth - live readout of the AZ encoder (hal/azimuth) to check the
 * encoder PPR and direction in ProjConf.h.
 *
 *   sudo ./test_azimuth        turn the motor shaft one full turn: the count
 *                              should change by AZ_ENC_PPR * 4
 *   sudo ./test_azimuth zero   zero the count first
 */
#define _POSIX_C_SOURCE 200809L

#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "../src/ProjConf.h"
#include <hal/azimuth.h>

#define COUNTS_PER_MOTOR_REV (AZ_ENC_PPR * 4)

static volatile sig_atomic_t running = 1;
static void on_sigint(int s) { (void)s; running = 0; }

int main(int argc, char **argv) {
    signal(SIGINT, on_sigint);

    int kept = 0;
    if (azimuth_init(AZ_DEG_PER_COUNT, &kept) < 0) {
        fprintf(stderr, "azimuth_init() failed\n");
        return 1;
    }
    printf("Encoder %s\n", kept ? "already counting (count kept)" : "configured and zeroed");
    if (argc > 1 && !strcmp(argv[1], "zero")) {
        if (azimuth_zero() < 0) { fprintf(stderr, "azimuth_zero() failed\n"); return 1; }
        printf("Count zeroed\n");
    }

    printf("Spin the motor shaft 1 full turn: expect %d counts (Ctrl+C to stop)...\n",
           COUNTS_PER_MOTOR_REV);
    struct timespec ts = { .tv_sec = 0, .tv_nsec = 50000000L }; // 50 ms

    while (running) {
        if (azimuth_update() < 0) {
            fprintf(stderr, "\nazimuth_update() failed\n");
            break;
        }
        long long cnt = (long long)azimuth_get_count();
        printf("\rCount: %8lld | Motor revs: %7.3f | Dish AZ: %+8.2f deg   ",
               cnt, (double)cnt / COUNTS_PER_MOTOR_REV, azimuth_get_deg());
        fflush(stdout);
        nanosleep(&ts, NULL);
    }

    printf("\nDone.\n");
    return 0;
}
