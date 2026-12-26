// Copyright 2026 Liohtml (@Liohtml)
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The volume OSD state machine. All levels are fixed point so the Cortex-M0 never touches a
// float: level and target are Q8 percent (0..100*256), alpha is 0..255. The animation mirrors
// the sf90 host OSD -- fade the whole frame to a deep rose, sweep a white bar in from empty to
// the level, hold, then drain the bar and fade the background back in -- but runs here, so it
// works on top of every lighting mode and on any computer.
#include "sf_volume.h"

#include <string.h>

#define VOL_FULL (100u * 256u)
#define VOL_STEP (SF_VOL_STEP_PCT * 256u)
#define HOLD_MS  820u
#define FADE_IN_TC   45u  // ~22/s fade in
#define FADE_OUT_TC  110u // ~9/s fade out
#define LEVEL_IN_TC  40u  // ~25/s fill
#define LEVEL_OUT_TC 62u  // ~16/s drain
#define DT_MAX    100u    // longest step a stalled frame may count

// A held volume key repeats at the same cadence as X11's default keyboard auto-repeat (660 ms
// delay, 25 repeats/s = 40 ms). Matching the host keeps the counted level in step with the mixer
// while Fn+Left/Right are held down.
#define REPEAT_DELAY_MS 660u
#define REPEAT_MS       40u

typedef struct {
    uint16_t target;  // Q8 percent, 0..VOL_FULL
    uint16_t level;   // Q8 percent, eased towards target (or 0 on the way out)
    uint16_t hold_ms; // remaining hold before the bar starts to leave
    uint32_t last_ms; // clock of the previous advance
    uint8_t  alpha;   // 0..255 visibility
    bool     show;    // hold window still running
    bool     muted;
    bool     anchor; // re-seed the clock on the next advance (idle -> visible)

    bool                held;         // a volume key is physically down
    sf_volume_action_t  held_action;  // which one
    uint32_t            held_ms;      // time since the press
    uint32_t            next_repeat;  // held_ms at which the next repeat fires
} sf_volume_state_t;

static sf_volume_state_t vol;

// Same palette as the sf90 host OSD so the keyboard bar and the studio preview agree.
static const uint8_t TRACK[3]       = {46, 13, 37};
static const uint8_t TRACK_MUTE[3]  = {58, 14, 27};
static const uint8_t STROKE[3]      = {255, 252, 255};
static const uint8_t STROKE_MUTE[3] = {255, 122, 168};
static const uint8_t HALO[3]        = {255, 190, 235};

// Faint pink-white spill from each lit bar cell onto the rows around it. The weights are
// 0.17 * exp(-(d / 0.82)^2) * 255 (rounded) from the SF's LED geometry (see keyboard.json), for
// every non-bar LED within 2.25 key units. Kept as a table so the hot path just scales.
typedef struct {
    uint8_t led;
    uint8_t cell;
    uint8_t weight;
} sf_vol_spill_t;

static const sf_vol_spill_t SPILL[] = {
    {16, 0, 9},  {17, 0, 5},  {29, 0, 2},  {45, 0, 6},  {46, 0, 7},
    {16, 1, 1},  {17, 1, 9},  {18, 1, 5},  {46, 1, 6},  {47, 1, 7},
    {17, 2, 1},  {18, 2, 9},  {19, 2, 5},  {47, 2, 6},  {48, 2, 7},
    {18, 3, 1},  {19, 3, 9},  {20, 3, 5},  {48, 3, 6},  {49, 3, 7},
    {19, 4, 1},  {20, 4, 9},  {21, 4, 5},  {49, 4, 6},  {50, 4, 7},
    {20, 5, 1},  {21, 5, 9},  {22, 5, 5},  {50, 5, 6},  {51, 5, 7},
    {21, 6, 1},  {22, 6, 9},  {23, 6, 5},  {51, 6, 6},  {52, 6, 7},
    {22, 7, 1},  {23, 7, 9},  {24, 7, 5},  {52, 7, 6},  {53, 7, 7},
    {23, 8, 1},  {24, 8, 9},  {25, 8, 5},  {53, 8, 6},  {54, 8, 7},
    {24, 9, 1},  {25, 9, 9},  {26, 9, 5},  {54, 9, 6},  {55, 9, 7},
    {25, 10, 1}, {26, 10, 9}, {27, 10, 5}, {55, 10, 6}, {56, 10, 1},
    {26, 11, 1}, {27, 11, 9}, {42, 11, 6}, {56, 11, 8},
};

static uint8_t mix8(uint8_t a, uint8_t b, uint8_t t) {
    const int32_t d = (int32_t)b - (int32_t)a;
    int32_t       v = (int32_t)a + (d * (int32_t)t + (d >= 0 ? 127 : -127)) / 255;
    if (v < 0) v = 0;
    if (v > 255) v = 255;
    return (uint8_t)v;
}

static uint8_t add8(uint8_t a, uint8_t b) {
    const uint16_t v = (uint16_t)a + b;
    return (uint8_t)(v > 255u ? 255u : v);
}

// x^2 * (3 - 2x) for x in 0..255, returning 0..255.
static uint8_t smooth8(uint8_t x) {
    const uint32_t t = x;
    return (uint8_t)(t * t * (3u * 255u - 2u * t) / (255u * 255u));
}

// First-order approach towards target with time constant tc, rounded up so it really arrives.
static int32_t approach(int32_t cur, int32_t target, uint32_t dt, uint32_t tc) {
    const int32_t d = target - cur;
    if (d == 0 || dt == 0) return cur;
    const uint32_t dist = (uint32_t)(d < 0 ? -d : d);
    uint32_t       step = (dist * dt + tc - 1u) / tc;
    if (step > dist) step = dist;
    return d > 0 ? cur + (int32_t)step : cur - (int32_t)step;
}

static void step_target(sf_volume_action_t action) {
    switch (action) {
        case SF_VOL_UP:
            vol.target = vol.target > VOL_FULL - VOL_STEP ? VOL_FULL : (uint16_t)(vol.target + VOL_STEP);
            break;
        case SF_VOL_DOWN:
            vol.target = vol.target < VOL_STEP ? 0 : (uint16_t)(vol.target - VOL_STEP);
            break;
        case SF_VOL_MUTE:
            vol.muted = !vol.muted;
            break;
    }
}

static void advance(uint32_t now_ms) {
    uint32_t dt = 0;
    if (vol.anchor) {
        vol.anchor  = false;
        vol.last_ms = now_ms;
    } else {
        dt = now_ms - vol.last_ms;
        vol.last_ms = now_ms;
        if (dt > DT_MAX) dt = DT_MAX;
    }

    // Keep the bar up while a volume key is held. Up/down step again at the host's repeat cadence;
    // mute must not toggle back and forth, it just keeps its rose bar visible until released.
    if (vol.held) {
        if (vol.held_action == SF_VOL_MUTE) {
            vol.show    = true;
            vol.hold_ms = HOLD_MS;
        } else {
            vol.held_ms += dt;
            while (vol.held_ms >= vol.next_repeat) {
                step_target(vol.held_action);
                vol.show      = true;
                vol.hold_ms   = HOLD_MS;
                vol.next_repeat += REPEAT_MS;
            }
        }
    }

    if (vol.show) {
        if (vol.hold_ms > dt) {
            vol.hold_ms = (uint16_t)(vol.hold_ms - dt);
        } else {
            vol.hold_ms = 0;
            vol.show    = false;
        }
    }
    vol.alpha = (uint8_t)approach(vol.alpha, vol.show ? 255 : 0, dt, vol.show ? FADE_IN_TC : FADE_OUT_TC);
    vol.level = (uint16_t)approach(vol.level, vol.show ? vol.target : 0, dt, vol.show ? LEVEL_IN_TC : LEVEL_OUT_TC);
    if (!vol.show && vol.alpha == 0) {
        vol.level  = 0;
        vol.anchor = true; // idle: the next appearance starts from a clean clock
    }
}

void sf_volume_reset(void) {
    memset(&vol, 0, sizeof(vol));
    vol.target = 50u * 256u;
    vol.anchor = true;
}

void sf_volume_key(sf_volume_action_t action) {
    if (!vol.show && vol.alpha == 0) {
        vol.level  = 0; // sweep up from empty when the bar appears
        vol.anchor = true;
    }
    step_target(action);
    vol.show    = true;
    vol.hold_ms = HOLD_MS;
}

void sf_volume_key_press(sf_volume_action_t action) {
    sf_volume_key(action);
    vol.held        = true;
    vol.held_action = action;
    vol.held_ms     = 0;
    vol.next_repeat = REPEAT_DELAY_MS;
}

void sf_volume_key_release(sf_volume_action_t action) {
    if (vol.held && vol.held_action == action) {
        vol.held        = false;
        vol.held_ms     = 0;
        vol.next_repeat = 0;
    }
}

void sf_volume_set(uint8_t percent, bool muted, bool show) {
    if (percent > 100) percent = 100;
    vol.target = (uint16_t)((uint16_t)percent * 256u);
    vol.muted  = muted;
    if (show) {
        if (!vol.show && vol.alpha == 0) {
            vol.level  = 0;
            vol.anchor = true;
        }
        vol.show    = true;
        vol.hold_ms = HOLD_MS;
    }
}

bool sf_volume_active(void) {
    return vol.show || vol.alpha > 0;
}

bool sf_volume_blend(const uint8_t src[SF_LED_COUNT][3], uint8_t dst[SF_LED_COUNT][3], uint32_t now_ms) {
    advance(now_ms);
    if (vol.alpha == 0) return false;
    memcpy(dst, src, SF_LED_COUNT * 3u);

    const uint8_t a  = vol.alpha;
    const uint8_t sa = smooth8(a);

    // 1. Fade the whole frame to a deep rose so the bar is the only bright thing left.
    for (uint8_t i = 0; i < SF_LED_COUNT; i++) {
        const uint8_t r  = dst[i][0], g = dst[i][1], b = dst[i][2];
        const uint8_t dr = (uint8_t)(8u + (uint16_t)r * 13u / 255u);
        const uint8_t dg = (uint8_t)(1u + (uint16_t)g * 4u / 255u);
        const uint8_t db = (uint8_t)(6u + (uint16_t)b * 11u / 255u);
        dst[i][0]        = mix8(r, dr, sa);
        dst[i][1]        = mix8(g, dg, sa);
        dst[i][2]        = mix8(b, db, sa);
    }

    // 2. Twelve cells, left to right: fill is the level in cells (Q8 fixed point), with a smooth
    //    leading edge on the cell currently filling.
    uint8_t        segs[SF_VOL_BAR_COUNT];
    const uint32_t fill = (uint32_t)vol.level * SF_VOL_BAR_COUNT / 100u;
    for (uint8_t k = 0; k < SF_VOL_BAR_COUNT; k++) {
        uint16_t x = 0;
        const uint32_t pos = (uint32_t)k * 256u;
        if (fill > pos) {
            x = (uint16_t)(fill - pos);
            if (x > 255u) x = 255u;
        }
        segs[k] = smooth8((uint8_t)x);
    }

    // 3. Faint spill from the lit cells onto the neighbouring rows.
    for (uint8_t p = 0; p < sizeof(SPILL) / sizeof(SPILL[0]); p++) {
        const sf_vol_spill_t *s = &SPILL[p];
        if (segs[s->cell] == 0) continue;
        const uint32_t k = (uint32_t)segs[s->cell] * a * s->weight / (255u * 255u);
        if (k == 0) continue;
        dst[s->led][0] = add8(dst[s->led][0], (uint8_t)(HALO[0] * k / 255u));
        dst[s->led][1] = add8(dst[s->led][1], (uint8_t)(HALO[1] * k / 255u));
        dst[s->led][2] = add8(dst[s->led][2], (uint8_t)(HALO[2] * k / 255u));
    }

    // 4. Dark rose track on unlit cells, crisp white (or muted rose) on lit cells.
    const uint8_t *track  = vol.muted ? TRACK_MUTE : TRACK;
    const uint8_t *stroke = vol.muted ? STROKE_MUTE : STROKE;
    for (uint8_t k = 0; k < SF_VOL_BAR_COUNT; k++) {
        const uint8_t i = (uint8_t)(SF_VOL_BAR_FIRST + k);
        dst[i][0]       = mix8(dst[i][0], mix8(track[0], stroke[0], segs[k]), a);
        dst[i][1]       = mix8(dst[i][1], mix8(track[1], stroke[1], segs[k]), a);
        dst[i][2]       = mix8(dst[i][2], mix8(track[2], stroke[2], segs[k]), a);
    }
    return true;
}

uint8_t sf_volume_target_percent(void) {
    return (uint8_t)((vol.target + 128u) / 256u);
}

uint8_t sf_volume_level_percent(void) {
    return (uint8_t)((vol.level + 128u) / 256u);
}

uint8_t sf_volume_alpha(void) {
    return vol.alpha;
}

bool sf_volume_muted(void) {
    return vol.muted;
}
