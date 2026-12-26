// Copyright 2026 Liohtml (@Liohtml)
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Firmware-side volume OSD: a smooth bar the keyboard draws itself whenever its own volume keys
// are pressed, on top of whatever is already lighting the LEDs. It depends on no operating
// system: the keyboard can only count its own presses, so sf_volume_set() lets a host program
// send the real mixer level over raw HID to keep the fill honest. The state machine is plain C
// with integer math, time passed in by the caller, and covered by tests/lighting on the host.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "sf_leds.h"

// The twelve home-row LEDs the bar sits on: A S D F G H J K L ; ' # (LED indices 30..41).
#define SF_VOL_BAR_FIRST 30
#define SF_VOL_BAR_COUNT 12

// One press steps the level by this much; matches the wpctl ... 5%+/- rule in the default setup.
#define SF_VOL_STEP_PCT 5

typedef enum {
    SF_VOL_UP,
    SF_VOL_DOWN,
    SF_VOL_MUTE,
} sf_volume_action_t;

// Back to the power-on state: hidden, 50% target, not muted.
void sf_volume_reset(void);

// A single volume step (summon the OSD and change the tracked level once).
void sf_volume_key(sf_volume_action_t action);

// A physical volume key held down: press steps once immediately, then repeats at the host's
// auto-repeat cadence (660 ms delay, 25/s -- the X11 defaults this setup uses) while held, and
// keeps the bar on screen for the whole hold. Release lets the normal hold/fade play out.
void sf_volume_key_press(sf_volume_action_t action);
void sf_volume_key_release(sf_volume_action_t action);

// A level reported by the host (0..100, muted). show = also summon the OSD if it is hidden.
void sf_volume_set(uint8_t percent, bool muted, bool show);

// True while the OSD is on screen (holding or fading).
bool sf_volume_active(void);

// Blend the OSD over src (raw frame colours) into dst. Advances the animation to now_ms (the
// caller's millisecond clock). Returns false and leaves dst untouched while nothing is visible.
bool sf_volume_blend(const uint8_t src[SF_LED_COUNT][3], uint8_t dst[SF_LED_COUNT][3], uint32_t now_ms);

// State, for the host tests and the host protocol.
uint8_t sf_volume_target_percent(void);
uint8_t sf_volume_level_percent(void);
uint8_t sf_volume_alpha(void);
bool    sf_volume_muted(void);
