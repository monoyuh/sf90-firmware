// Copyright 2026 Liohtml (@Liohtml)
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

/* NUC126 USBD gives every logical endpoint its own IN and OUT hardware endpoint
   (hal_usb_lld.c _HW_IN/OUT_EPN), so raw HID can share one endpoint number for both
   directions: keeps us within USB_MAX_ENDPOINTS = 3. */
#define USB_ENDPOINTS_ARE_REORDERABLE

/* QMK's default row-select settle time (CPU_CLOCK / 4 MHz); chibios_config.h defines no
   CPU_CLOCK for NUMICRO. */
#define GPIO_INPUT_PIN_DELAY (NUC126_HCLK / 1000000L / 4)

/* Lowest-latency input path:
 * - 1 ms USB polling (also QMK's default, set explicitly).
 * - Per-key eager debounce (sf_debounce.c): press and release are reported on the scan that
 *   sees them, then only that key is locked out. Normal typing uses a 15 ms lockout because
 *   1 ms and 5 ms both let switch bounce through (Super+Enter fired repeatedly); osu! mode
 *   switches to the 1 ms lockout for the fastest re-press response.
 * - QMK_KEYS_PER_SCAN is kept as requested; this QMK revision no longer has a scan loop that
 *   consumes it (the matrix reports every changed key in one scan). */
#define USB_POLLING_INTERVAL_MS 1
#define DEBOUNCE 15
#define SF_OSU_DEBOUNCE 1
#define QMK_KEYS_PER_SCAN 4

/* matrix_delay.c busy-waits this many microseconds after unselecting a row. The generic
 * wait_us() goes through ChibiOS chThdSleepMicroseconds(), and with the 100 us system tick
 * (CH_CFG_ST_FREQUENCY 10000) even 30 us sleeps a whole tick per row (~500 us per scan). */
#define MATRIX_IO_DELAY 2
