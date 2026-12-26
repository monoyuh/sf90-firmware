// Copyright 2026 Liohtml (@Liohtml)
// SPDX-License-Identifier: GPL-2.0-or-later
#include "sf_osu.h"
#include "lighting.h"

static bool osu_o_swallowed;

bool sf_osu_keycode(uint16_t keycode, keyrecord_t *record) {
    if (keycode == KC_O) {
        if (record->event.pressed) {
            // Consume the O so the chord does not type an O (or trigger a host Super+O binding).
            if ((get_mods() & MOD_MASK_GUI) != 0) {
                osu_o_swallowed = true;
                sf_osu_toggle();
                return false;
            }
        } else if (osu_o_swallowed) {
            osu_o_swallowed = false;
            return false;
        }
        return true;
    }
    // Everything else, Z and X included, is an ordinary key press. osu! mode only changes the
    // lighting (and the debounce timing), never the typed reports.
    return true;
}
