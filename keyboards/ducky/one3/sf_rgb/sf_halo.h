// Copyright 2026 Liohtml (@Liohtml)
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Halo colour for one LED: electric purple #BF00FF base scaled by the RGB Matrix brightness,
// blended to white while a key is held and fading back to purple over the speed-controlled
// reactive window after it is released. Shared by QMK's SF_HALO effect and osu! mode's Z/X LEDs
// so they match. The state and colour math live in lighting.c.
#pragma once

#include <stdint.h>

#include "rgb_matrix.h"
#include "lib/lib8tion/lib8tion.h"

void sf_halo_reset(void);
void sf_halo_colour(uint8_t led, uint8_t val, uint8_t speed, uint8_t *r, uint8_t *g, uint8_t *b);
