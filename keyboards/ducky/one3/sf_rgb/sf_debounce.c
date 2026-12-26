// Copyright 2026 Liohtml (@Liohtml)
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Per-key eager debounce with a different lockout per mode: DEBOUNCE ms normally, and
// SF_OSU_DEBOUNCE ms while osu! mode is active. Presses and releases are still reported
// on the scan that sees them; only the affected key is locked out afterwards.
//
// Derived from QMK's sym_eager_pk.c:
// Copyright 2017 Alex Ong <the.onga@gmail.com>
// Copyright 2021 Simon Arlott

#include "debounce.h"
#include "timer.h"
#include "util.h"

#include "lighting.h"

#ifndef DEBOUNCE
#    define DEBOUNCE 15
#endif

#ifndef SF_OSU_DEBOUNCE
#    define SF_OSU_DEBOUNCE 1
#endif

#if DEBOUNCE > UINT8_MAX || SF_OSU_DEBOUNCE > UINT8_MAX
#    error "debounce lockouts must fit in uint8_t"
#endif

#define DEBOUNCE_ELAPSED 0

typedef uint8_t debounce_counter_t;

static debounce_counter_t debounce_counters[MATRIX_ROWS_PER_HAND * MATRIX_COLS];
static bool               counters_need_update;
static bool               matrix_need_update;
static bool               cooked_changed;

void debounce_init(void) {}

static inline uint8_t active_debounce_ms(void) {
    return sf_osu_active() ? SF_OSU_DEBOUNCE : DEBOUNCE;
}

static inline void update_debounce_counters(uint8_t elapsed_time) {
    counters_need_update = false;
    matrix_need_update   = false;

    for (uint8_t row = 0; row < MATRIX_ROWS_PER_HAND; row++) {
        uint16_t row_offset = row * MATRIX_COLS;

        for (uint8_t col = 0; col < MATRIX_COLS; col++) {
            uint16_t index = row_offset + col;

            if (debounce_counters[index] != DEBOUNCE_ELAPSED) {
                if (debounce_counters[index] <= elapsed_time) {
                    debounce_counters[index] = DEBOUNCE_ELAPSED;
                    matrix_need_update       = true;
                } else {
                    debounce_counters[index] -= elapsed_time;
                    counters_need_update = true;
                }
            }
        }
    }
}

static inline void transfer_matrix_values(matrix_row_t raw[], matrix_row_t cooked[]) {
    const uint8_t lockout = active_debounce_ms();
    matrix_need_update    = false;

    for (uint8_t row = 0; row < MATRIX_ROWS_PER_HAND; row++) {
        uint16_t     row_offset   = row * MATRIX_COLS;
        matrix_row_t delta        = raw[row] ^ cooked[row];
        matrix_row_t existing_row = cooked[row];

        for (uint8_t col = 0; col < MATRIX_COLS; col++) {
            uint16_t     index    = row_offset + col;
            matrix_row_t col_mask = (MATRIX_ROW_SHIFTER << col);

            if (delta & col_mask) {
                if (debounce_counters[index] == DEBOUNCE_ELAPSED) {
                    debounce_counters[index] = lockout;
                    counters_need_update     = true;
                    existing_row ^= col_mask;
                    cooked_changed = true;
                }
            }
        }
        cooked[row] = existing_row;
    }
}

bool debounce(matrix_row_t raw[], matrix_row_t cooked[], bool changed) {
    static fast_timer_t last_time;
    bool                updated_last = false;
    cooked_changed                   = false;

    if (counters_need_update) {
        fast_timer_t now          = timer_read_fast();
        fast_timer_t elapsed_time = TIMER_DIFF_FAST(now, last_time);

        last_time    = now;
        updated_last = true;

        if (elapsed_time > 0) {
            update_debounce_counters(MIN(elapsed_time, UINT8_MAX));
        }
    }

    if (changed || matrix_need_update) {
        if (!updated_last) {
            last_time = timer_read_fast();
        }

        transfer_matrix_values(raw, cooked);
    }

    return cooked_changed;
}
