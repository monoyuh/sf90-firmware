// Copyright 2026 Liohtml (@Liohtml)
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Halo for the One 3 SF RGB: electric purple base, white while a key is held, fading back to
// purple over the speed-controlled reactive window once it is released. Runs at the RGB Matrix
// brightness value (lighting.c raises Halo to SF_BRIGHTNESS_MAX). The colour math lives in
// lighting.c/sf_halo.h so osu! mode's Z/X LEDs can run the same effect.

// !!! DO NOT ADD #pragma once !!! //

RGB_MATRIX_EFFECT(SF_HALO)
RGB_MATRIX_EFFECT(SF_FRAME)

#ifdef RGB_MATRIX_CUSTOM_EFFECT_IMPLS

#include "sf_halo.h"

static bool SF_HALO(effect_params_t *params) {
    RGB_MATRIX_USE_LIMITS(led_min, led_max);

    // Electric purple #BF00FF, scaled by the configured brightness (255 for Halo).
    const uint8_t val   = rgb_matrix_config.hsv.v;
    const uint8_t speed = rgb_matrix_config.speed;

    for (uint8_t i = led_min; i < led_max; i++) {
        RGB_MATRIX_TEST_LED_FLAGS();

        uint8_t r, g, b;
        sf_halo_colour(i, val, speed, &r, &g, &b);
        rgb_matrix_set_color(i, r, g, b);
    }

    return rgb_matrix_check_finished_leds(led_max);
}

// Empty slot for frames painted entirely by rgb_matrix_indicators_kb (custom layers, host
// frames, osu! mode with the effect off). QMK only calls the indicator hooks while a non-NONE
// effect is rendering, so those modes use this instead of RGB_MATRIX_NONE.
static bool SF_FRAME(effect_params_t *params) {
    (void)params;
    return false;
}

#endif // RGB_MATRIX_CUSTOM_EFFECT_IMPLS
