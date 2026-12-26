// Copyright 2026 Liohtml (@Liohtml)
// SPDX-License-Identifier: GPL-2.0-or-later
//
// osu! mode key handling: Super+O toggles the mode. Every key, Z and X included, keeps typing
// normally; osu! mode only changes the lighting and debounce timing. Kept out of lighting.c so
// the lighting state machine stays testable on the host without the QMK report plumbing.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef SF_OSU_HOST_TEST
#    include "qmk_stub.h"
#else
#    include "quantum.h"
#endif

// false = the press/release was consumed by osu! mode; true = let QMK carry on.
bool sf_osu_keycode(uint16_t keycode, keyrecord_t *record);
