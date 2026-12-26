// Copyright 2026 Liohtml (@Liohtml)
// SPDX-License-Identifier: GPL-2.0-or-later
//
// NUC126 column settle time between scanned rows. QMK's default matrix_io_delay() uses wait_us(),
// which on this ChibiOS port is chThdSleepMicroseconds(); with CH_CFG_ST_FREQUENCY = 10000 that
// sleeps a 100 us tick even for 30 us, so five rows cost ~500 us per matrix scan. Busy-wait the
// configured MATRIX_IO_DELAY microseconds with wait_cpuclock() instead, leaving the main loop
// free to service USB raw HID and LED work without stalling.
#include "quantum.h"
#include "wait.h"

void matrix_io_delay(void) {
    for (uint8_t i = 0; i < MATRIX_IO_DELAY; i++) {
        wait_cpuclock(NUC126_HCLK / 1000000L);
    }
}
