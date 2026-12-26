// Copyright 2026 Liohtml (@Liohtml)
// SPDX-License-Identifier: GPL-2.0-or-later
//
// See lighting.h for what this owns. The state machine is plain C and is covered by
// tests/lighting on the host; the few calls into QMK's RGB Matrix are stubbed there, so what the
// host test cannot answer is whether the right effect comes out -- the device check does that.
#include "lighting.h"

#include <string.h>

#include "fmc.h"
#include "host_rgb.h"
#include "sf_volume.h"

#ifndef SF_LIGHTING_HOST_TEST
#    include "led_map.h"
#    include "sf_halo.h"
#    include "sf_osu.h"
#    define SF_SPLASH_MS   1800 // boot/exit ripple, and the ripple part of entering osu! mode
#    define SF_OSU_FADE_MS 500  // tail of that ripple that fades the whole board to black
#    define SF_OSU_IN_MS   550  // Esc and Z/X then glow in over this long
#    define SF_REVEAL_MS   500  // boot/exit: crossfade from the splash's last frame into the effect
static void     splash_start(bool osu_in);
static uint32_t splash_started_at;
static bool     splash_active;
static bool     splash_osu_in;
static bool     reveal_active;
static uint32_t reveal_started_at;
static uint8_t  splash_frame[SF_LED_COUNT][3]; // last painted splash frame, start of the reveal fade

// Halo reacts to held keys: while a switch is down its LED stays white; the release starts the
// fade back to purple (same speed-controlled window as QMK's reactive effects). A small fallback
// to QMK's hit tracker still catches taps shorter than a render frame.
static uint32_t halo_release_ms[SF_LED_COUNT];
static uint8_t  halo_held[(SF_LED_COUNT + 7) / 8];
static uint8_t  halo_fading[(SF_LED_COUNT + 7) / 8];

void sf_halo_reset(void) {
    memset(halo_release_ms, 0, sizeof(halo_release_ms));
    memset(halo_held, 0, sizeof(halo_held));
    memset(halo_fading, 0, sizeof(halo_fading));
}

static uint8_t halo_fade_mix(uint32_t age_ms, uint8_t speed) {
    const uint16_t tick   = age_ms > 65535u ? 65535u : (uint16_t)age_ms;
    const uint16_t offset = scale16by8(tick, qadd8(speed, 1));
    return offset >= 255 ? 0 : (uint8_t)(255 - offset);
}

void sf_halo_colour(uint8_t led, uint8_t val, uint8_t speed, uint8_t *r, uint8_t *g, uint8_t *b) {
    const uint8_t base_r = scale8(191, val);
    const uint8_t base_b = scale8(255, val);
    uint8_t       mix    = 0;

    if (led < SF_LED_COUNT) {
        const uint8_t hw   = led_hw[led];
        const uint8_t bit  = (uint8_t)(1u << (led & 7));
        const uint8_t slot = led >> 3;
        if (matrix_is_on(hw >> 4, hw & 15)) {
            halo_held[slot] |= bit;
            halo_fading[slot] &= (uint8_t)~bit;
            mix = 255;
        } else if (halo_held[slot] & bit) {
            halo_held[slot] &= (uint8_t)~bit;
            halo_fading[slot] |= bit;
            halo_release_ms[led] = timer_read32();
            mix                  = 255;
        } else if (halo_fading[slot] & bit) {
            const uint32_t age = timer_elapsed32(halo_release_ms[led]);
            mix                = halo_fade_mix(age, speed);
            if (mix == 0) halo_fading[slot] &= (uint8_t)~bit;
        }
    }

    // QMK's press tracker covers taps that start and end between two frame renders; while a key
    // is held or its release fade is running, the hand-tracked mix above is the brighter one.
    const uint16_t max_tick = 65535 / qadd8(speed, 1);
    uint16_t       tick     = max_tick;
    for (int8_t j = (int8_t)g_last_hit_tracker.count - 1; j >= 0; j--) {
        if (g_last_hit_tracker.index[j] == led && g_last_hit_tracker.tick[j] < tick) {
            tick = g_last_hit_tracker.tick[j];
            break;
        }
    }
    const uint16_t offset      = scale16by8(tick, qadd8(speed, 1));
    const uint8_t  tracker_mix = offset >= 255 ? 0 : (uint8_t)(255 - offset);
    if (tracker_mix > mix) mix = tracker_mix;

    *r = lerp8by8(base_r, val, mix);
    *g = lerp8by8(0, val, mix);
    *b = lerp8by8(base_b, val, mix);
}
#endif

static sf_lighting_state_t st;
static uint8_t             custom[SF_CUSTOM_LAYERS][SF_LED_COUNT][3];
static sf_rgb_t            host_frame[SF_LED_COUNT];
static uint8_t             effect_before_off = SF_EFFECT_HALO;
static bool                painting;
static bool                osu_active;
static bool                volume_frame_owned; // the OFF effect was handed to SF_FRAME for the OSD

// Ducky's effect names mapped onto QMK's effects. Where no QMK effect matches the Ducky one closely,
// the nearest in character was chosen rather than something written from scratch -- a hand-rolled
// effect would have to be maintained against QMK's own animation framework for little gain.
//   Radar is the weakest match: Ducky sweeps a line, DUAL_BEACON rotates two. Noted, not fixed.
static const uint8_t qmk_effect[SF_EFFECT_COUNT] = {
    [SF_EFFECT_FULL_BACKLIT]    = RGB_MATRIX_SOLID_COLOR,
    [SF_EFFECT_WAVE]            = RGB_MATRIX_CYCLE_LEFT_RIGHT,
    [SF_EFFECT_COLOR_CYCLE]     = RGB_MATRIX_CYCLE_ALL,
    [SF_EFFECT_RAIN_DROP]       = RGB_MATRIX_RAINDROPS,
    [SF_EFFECT_RIPPLE]          = RGB_MATRIX_SPLASH,
    [SF_EFFECT_RAINBOW_REACTIVE]= RGB_MATRIX_SOLID_REACTIVE_MULTIWIDE,
    [SF_EFFECT_REACTIVE]        = RGB_MATRIX_SOLID_REACTIVE_SIMPLE,
    [SF_EFFECT_HALO]            = RGB_MATRIX_CUSTOM_SF_HALO,
    [SF_EFFECT_BREATHE]         = RGB_MATRIX_BREATHING,
    [SF_EFFECT_RADAR]           = RGB_MATRIX_DUAL_BEACON,
    [SF_EFFECT_LASER]           = RGB_MATRIX_MULTISPLASH,
    [SF_EFFECT_OFF]             = RGB_MATRIX_NONE,
};

// Push the state into QMK. A custom layer, host mode and osu! mode are painted in the indicator
// hook instead, so they run the empty SF_FRAME effect: QMK only calls the hook while a non-NONE
// effect is rendering, and RGB_MATRIX_NONE would leave them dark.
static void apply(void) {
#ifndef SF_LIGHTING_HOST_TEST
    sf_halo_reset(); // mode/effect changes drop any stale held/release state
#endif
    bool own_frame = osu_active || st.mode == SF_MODE_HOST || st.layer == SF_LAYER_CM1 || st.layer == SF_LAYER_CM2;
    // With the effect switched off there is normally no frame to draw on. While the volume OSD
    // is up or the post-splash fade is still running, hand the slot to SF_FRAME so QMK keeps
    // flushing (and the driver keeps compositing); every other effect renders on its own and
    // simply continues underneath the bar.
    if (qmk_effect[st.effect] == RGB_MATRIX_NONE) {
        if (sf_volume_active()) own_frame = true;
#ifndef SF_LIGHTING_HOST_TEST
        if (reveal_active) own_frame = true; // keep the crossfade animating down to black
#endif
    }
#ifndef SF_LIGHTING_HOST_TEST
    if (splash_active) own_frame = true; // the animation paints every LED, even with the effect off
#endif
    rgb_matrix_mode_noeeprom(own_frame ? RGB_MATRIX_CUSTOM_SF_FRAME : qmk_effect[st.effect]);
    rgb_matrix_set_speed_noeeprom(st.speed);
    rgb_matrix_sethsv_noeeprom(0, 255, st.brightness); // hue/sat stay where the effect wants them
}

static void defaults(void) {
    memset(&st, 0, sizeof(st));
    memset(custom, 0, sizeof(custom));
    memset(host_frame, 0, sizeof(host_frame));
    st.mode       = SF_MODE_DEVICE;
    st.effect     = SF_EFFECT_HALO;
    st.speed      = 255;
    st.brightness = SF_BRIGHTNESS_MAX;
    st.layer      = SF_LAYER_EFFECT;
    painting      = false;
    osu_active    = false;
}

void sf_lighting_init(void) {
    defaults();
    sf_volume_reset();
    volume_frame_owned = false;
    sf_settings_t s;
    if (sf_settings_load(&s)) {
        st.mode       = SF_MODE_DEVICE; // see sf_lighting_save; older slots may still hold host mode
        st.effect     = s.effect < SF_EFFECT_COUNT ? s.effect : SF_EFFECT_HALO;
        st.speed      = s.speed;
        st.brightness = s.brightness;
        st.layer      = s.layer <= SF_LAYER_CM2 ? s.layer : SF_LAYER_EFFECT; // host layer is not a saved one
        memcpy(custom, s.per_key, sizeof(custom));
    }
    // Halo runs at the full brightness ceiling even when the saved slot still holds an older level.
    if (st.effect == SF_EFFECT_HALO) st.brightness = SF_BRIGHTNESS_MAX;
    effect_before_off = st.effect == SF_EFFECT_OFF ? SF_EFFECT_HALO : st.effect;
    apply();
}

void sf_lighting_save(void) {
    sf_settings_t s;
    memset(&s, 0, sizeof(s));
    // Never the PC's mode. What gets saved is what the keyboard shows on its own: a saved host mode
    // would come back with an empty frame, and the timeout that rescues a crashed program does not
    // fire after a restart, so the keyboard would simply be dark with no way out.
    s.mode       = SF_MODE_DEVICE;
    s.effect     = st.effect;
    s.speed      = st.speed;
    s.brightness = st.brightness;
    s.layer      = st.layer;
    memcpy(s.per_key, custom, sizeof(custom));
    sf_settings_save(&s);
}

const sf_lighting_state_t *sf_lighting_state(void) {
    return &st;
}

sf_rgb_t sf_lighting_layer_colour(uint8_t layer, uint8_t led) {
    sf_rgb_t c = {0, 0, 0};
    if (layer == SF_LAYER_HOST) return led < SF_LED_COUNT ? host_frame[led] : c;
    if (layer < SF_LAYER_CM1 || layer > SF_LAYER_CM2 || led >= SF_LED_COUNT) return c;
    const uint8_t *p = custom[layer - SF_LAYER_CM1][led];
    c.r              = p[0];
    c.g              = p[1];
    c.b              = p[2];
    return c;
}

void sf_lighting_set_effect(uint8_t effect, uint8_t speed) {
    if (effect >= SF_EFFECT_COUNT) return;
    st.effect = effect;
    st.speed  = speed;
    if (effect != SF_EFFECT_OFF) effect_before_off = effect;
    if (effect == SF_EFFECT_HALO) st.brightness = SF_BRIGHTNESS_MAX;
    st.layer = SF_LAYER_EFFECT;
    apply();
}

void sf_lighting_next_effect(void) {
    sf_lighting_set_effect((uint8_t)((st.effect + 1) % SF_EFFECT_COUNT), st.speed);
}

void sf_lighting_prev_effect(void) {
    sf_lighting_set_effect((uint8_t)((st.effect + SF_EFFECT_COUNT - 1) % SF_EFFECT_COUNT), st.speed);
}

void sf_lighting_set_brightness(uint8_t level) {
    st.brightness = level; // full 0..SF_BRIGHTNESS_MAX (255) range
    apply();
}

void sf_lighting_select_layer(uint8_t layer) {
    if (layer > SF_LAYER_HOST) return;
    st.layer = layer;
    if (layer != SF_LAYER_CM1 && layer != SF_LAYER_CM2) painting = false;
    apply();
}

void sf_lighting_paint_key(uint8_t led, uint8_t r, uint8_t g, uint8_t b) {
    if (led >= SF_LED_COUNT) return;
    uint8_t layer = st.layer == SF_LAYER_CM2 ? 1 : 0; // paints into the selected custom layer
    custom[layer][led][0] = r;
    custom[layer][led][1] = g;
    custom[layer][led][2] = b;
}

void sf_lighting_set_mode(uint8_t mode) {
    st.mode = mode == SF_MODE_HOST ? SF_MODE_HOST : SF_MODE_DEVICE;
    apply();
}

void sf_lighting_host_frame(uint8_t first_led, uint8_t count, const sf_rgb_t *colours) {
    for (uint8_t i = 0; i < count && first_led + i < SF_LED_COUNT; i++)
        host_frame[first_led + i] = colours[i];
}

// The palette the paint mode cycles a key through: off, then eight hues, then white. One key press
// per step is the whole interaction -- no modifier chords to remember, and the key shows the result.
static const sf_rgb_t palette[] = {
    {0, 0, 0},     {255, 0, 0},   {255, 96, 0},  {255, 220, 0}, {0, 255, 0},
    {0, 255, 200}, {0, 80, 255},  {160, 0, 255}, {255, 255, 255},
};
#define PALETTE_LEN (sizeof(palette) / sizeof(palette[0]))

// While painting, a key press steps that key's colour instead of typing. Returns true when the
// press was consumed.
bool sf_lighting_paint_press(uint8_t led) {
    if (!painting || led >= SF_LED_COUNT) return false;
    sf_rgb_t cur  = sf_lighting_layer_colour(st.layer, led);
    size_t   next = 0;
    for (size_t i = 0; i < PALETTE_LEN; i++)
        if (palette[i].r == cur.r && palette[i].g == cur.g && palette[i].b == cur.b) {
            next = (i + 1) % PALETTE_LEN;
            break;
        }
    sf_lighting_paint_key(led, palette[next].r, palette[next].g, palette[next].b);
    return true;
}

bool sf_lighting_painting(void) {
    return painting;
}

static void osu_enter(void) {
    painting   = false; // keep Z/X typing instead of stepping custom-layer colours
    osu_active = true;
#ifndef SF_LIGHTING_HOST_TEST
    splash_start(true); // boot ripple, fade to black, then the Esc and Z/X lights glow in
#else
    apply(); // indicators own the frame even if the underlying effect is off
#endif
}

static void osu_exit(void) {
    osu_active = false;
#ifndef SF_LIGHTING_HOST_TEST
    splash_start(false); // and the regular splash on the way back out
#else
    apply();
#endif
}

bool sf_osu_active(void) {
    return osu_active;
}

void sf_osu_toggle(void) {
    if (osu_active)
        osu_exit();
    else
        osu_enter();
}

// The volume OSD is composited by the LED driver on top of whatever frame is being flushed. Only
// the OFF effect needs a hand: QMK stops rendering (and flushing) once it has cleared the LEDs, so
// the volume bar would freeze mid-sweep. Keep that slot on SF_FRAME while the OSD is up, and give
// it back to OFF the moment the bar has faded out. Other effects already render and carry on.
static void volume_frame_sync(void) {
    const bool active = sf_volume_active();
    if (active == volume_frame_owned) return;
    volume_frame_owned = active;
    if (st.effect == SF_EFFECT_OFF && st.mode == SF_MODE_DEVICE && st.layer == SF_LAYER_EFFECT && !osu_active) apply();
}

bool sf_lighting_keycode(uint16_t keycode, keyrecord_t *record) {
    if (keycode == KC_VOLU || keycode == KC_VOLD || keycode == KC_MUTE) {
        const sf_volume_action_t action =
            keycode == KC_VOLU ? SF_VOL_UP : keycode == KC_VOLD ? SF_VOL_DOWN : SF_VOL_MUTE;
        if (record->event.pressed) {
            sf_volume_key_press(action);
            volume_frame_sync(); // start the OSD before the tick gets to it
        } else {
            sf_volume_key_release(action);
        }
        return true; // still let QMK send the consumer key to the PC
    }
    if (!record->event.pressed) return keycode < SF_EFFECT_NEXT || keycode > SF_OSU_TOGGLE;

    switch (keycode) {
        case SF_EFFECT_NEXT:
            sf_lighting_next_effect();
            return false;
        case SF_EFFECT_PREV:
            sf_lighting_prev_effect();
            return false;
        case SF_SPEED_UP:
            sf_lighting_set_effect(st.effect, (uint8_t)(st.speed > 255 - SF_SPEED_STEP ? 255 : st.speed + SF_SPEED_STEP));
            return false;
        case SF_SPEED_DOWN:
            sf_lighting_set_effect(st.effect, (uint8_t)(st.speed < SF_SPEED_STEP ? 0 : st.speed - SF_SPEED_STEP));
            return false;
        case SF_BRIGHT_UP:
            sf_lighting_set_brightness((uint8_t)(st.brightness > SF_BRIGHTNESS_MAX - SF_BRIGHTNESS_STEP ? SF_BRIGHTNESS_MAX : st.brightness + SF_BRIGHTNESS_STEP));
            return false;
        case SF_BRIGHT_DOWN:
            sf_lighting_set_brightness((uint8_t)(st.brightness < SF_BRIGHTNESS_STEP ? 0 : st.brightness - SF_BRIGHTNESS_STEP));
            return false;
        case SF_LIGHT_OFF:
            // A toggle, not a one-way street: pressing it again brings back the effect that ran.
            if (st.effect == SF_EFFECT_OFF)
                sf_lighting_set_effect(effect_before_off, st.speed);
            else
                sf_lighting_set_effect(SF_EFFECT_OFF, st.speed);
            return false;
        case SF_SEL_EFFECT:
            sf_lighting_select_layer(SF_LAYER_EFFECT);
            return false;
        case SF_SEL_CM1:
            sf_lighting_select_layer(SF_LAYER_CM1);
            return false;
        case SF_SEL_CM2:
            sf_lighting_select_layer(SF_LAYER_CM2);
            return false;
        case SF_PAINT:
            // Only meaningful on a custom layer: on the effect layer there is nothing to paint.
            painting = (st.layer == SF_LAYER_CM1 || st.layer == SF_LAYER_CM2) ? !painting : false;
            return false;
        case SF_SAVE:
            sf_lighting_save();
            return false;
        case SF_OSU_TOGGLE:
            // Fn+O stays as a fallback for Super+O; one press toggles in and out.
            sf_osu_toggle();
            return false;
        default:
            return true; // not ours
    }
}

#ifndef SF_LIGHTING_HOST_TEST
static uint32_t splash_duration_ms(void) {
    return splash_osu_in ? SF_SPLASH_MS + SF_OSU_IN_MS : SF_SPLASH_MS;
}
#endif

void sf_lighting_tick(void) {
#ifndef SF_LIGHTING_HOST_TEST
    if (splash_active && timer_elapsed32(splash_started_at) >= splash_duration_ms()) {
        splash_active = false;
        if (splash_osu_in) {
            apply(); // osu! frame already eased itself in; hand straight over
        } else {
            reveal_active     = true; // crossfade splash_frame into the restored frame
            reveal_started_at = timer_read32();
            apply();
        }
    }
    if (reveal_active && timer_elapsed32(reveal_started_at) >= SF_REVEAL_MS) {
        reveal_active = false;
        apply(); // re-release the OFF slot; every other effect just carries on
    }
#endif
    volume_frame_sync(); // and the volume OSD's borrowed frame back to the OFF effect
}

#ifndef SF_LIGHTING_HOST_TEST

// Scale a channel by 0..255 without the 1/256 shortfall of scale8: 255 stays 255.
static inline uint8_t fade8(uint8_t v, uint8_t amount) {
    return (uint8_t)(((uint16_t)v * (uint16_t)(amount + 1u)) >> 8);
}

// The osu! frame: everything off except Esc white and the Halo effect on Z/X. scale lets the
// entering transition fade that exact frame up from black, so the hand-off is seamless.
static void paint_osu(uint8_t scale) {
    rgb_matrix_set_color_all(0, 0, 0);
    const uint8_t esc   = g_led_config.matrix_co[0][0];
    const uint8_t z     = g_led_config.matrix_co[3][2];
    const uint8_t x     = g_led_config.matrix_co[3][3];
    const uint8_t val   = rgb_matrix_config.hsv.v;
    const uint8_t speed = rgb_matrix_config.speed;
    if (esc != NO_LED) {
        const uint8_t white = fade8(255, scale);
        rgb_matrix_set_color(esc, white, white, white);
    }
    if (z != NO_LED) {
        uint8_t r, g, b;
        sf_halo_colour(z, val, speed, &r, &g, &b);
        rgb_matrix_set_color(z, fade8(r, scale), fade8(g, scale), fade8(b, scale));
    }
    if (x != NO_LED) {
        uint8_t r, g, b;
        sf_halo_colour(x, val, speed, &r, &g, &b);
        rgb_matrix_set_color(x, fade8(r, scale), fade8(g, scale), fade8(b, scale));
    }
}

// A short electric splash on boot and whenever osu! mode is entered or left: a white ripple
// grows from the centre over a purple trail, then hands over to the active frame. Painted in the
// indicator hook while apply() temporarily selects SF_FRAME so it works even with the effect off.
// Entering osu! mode, the ripple's last SF_OSU_FADE_MS fades the whole board to black first and
// then Esc and Z/X ease in, rather than snapping straight to the static osu! frame.
static void splash_start(bool osu_in) {
    splash_started_at = timer_read32();
    splash_osu_in     = osu_in;
    splash_active     = true;
    reveal_active     = false;
    apply(); // own the frame while the animation runs
}

static bool splash_render(void) {
    if (!splash_active) return false;
    uint32_t elapsed = timer_elapsed32(splash_started_at);
    if (elapsed >= splash_duration_ms()) return false; // sf_lighting_tick hands the frame back

    if (splash_osu_in && elapsed >= SF_SPLASH_MS) {
        // Ripple gone: ease the Esc/Z/X frame up from black with a smoothstep curve.
        uint32_t t     = elapsed - SF_SPLASH_MS;
        uint32_t x     = t * 256u / SF_OSU_IN_MS; // 0..255, reaching 255 before the hand-off
        if (x > 255u) x = 255u;
        uint32_t eased = x * x * (3u * 255u - 2u * x) / (255u * 255u);
        paint_osu((uint8_t)eased);
        return true;
    }

    uint8_t fade = 255;
    if (splash_osu_in && elapsed > SF_SPLASH_MS - SF_OSU_FADE_MS) {
        uint32_t f = (elapsed - (SF_SPLASH_MS - SF_OSU_FADE_MS)) * 255u / SF_OSU_FADE_MS;
        fade       = f >= 255u ? 0 : (uint8_t)(255u - f);
    }

    const uint16_t radius     = (uint16_t)((elapsed * 170u) / SF_SPLASH_MS);
    const uint8_t  trail_base = (uint8_t)(45 + (elapsed * 150u) / SF_SPLASH_MS);
    rgb_matrix_set_color_all(0, 0, 0);
    for (uint8_t i = 0; i < SF_LED_COUNT; i++) {
        int16_t dx = (int16_t)g_led_config.point[i].x - 112;
        int16_t dy = (int16_t)g_led_config.point[i].y - 32;
        if (dx < 0) dx = -dx;
        if (dy < 0) dy = -dy;
        const uint16_t dist  = (uint16_t)dx + (uint16_t)dy;
        const uint16_t delta = dist > radius ? dist - radius : radius - dist;
        const uint8_t  ring  = delta >= 26 ? 0 : (uint8_t)(255 - delta * 9);
        const uint8_t  trail = dist < radius ? trail_base : 0;
        uint8_t r = lerp8by8(scale8(191, trail), 255, ring);
        uint8_t g = lerp8by8(0, 255, ring);
        uint8_t b = lerp8by8(scale8(255, trail), 255, ring);
        if (fade != 255) {
            r = fade8(r, fade);
            g = fade8(g, fade);
            b = fade8(b, fade);
        }
        splash_frame[i][0] = r;
        splash_frame[i][1] = g;
        splash_frame[i][2] = b;
        rgb_matrix_set_color(i, r, g, b);
    }
    return true;
}

// Boot and osu! exit: the splash used to hand over with a sudden jump to the restored effect.
// Keep the ripple's final frame and crossfade from it to the real frame over SF_REVEAL_MS, so the
// board eases smoothly from the dimmer splash purple (or any other splash pixel) into whatever
// lighting was underneath. The driver calls this on every frame it publishes.
void sf_lighting_fade_frame(uint8_t frame[SF_LED_COUNT][3]) {
    if (!reveal_active) return;
    const uint32_t elapsed = timer_elapsed32(reveal_started_at);
    if (elapsed >= SF_REVEAL_MS) return;
    uint32_t x = elapsed * 256u / SF_REVEAL_MS;
    if (x > 255u) x = 255u;
    const uint8_t t = (uint8_t)(x * x * (3u * 255u - 2u * x) / (255u * 255u));
    for (uint8_t i = 0; i < SF_LED_COUNT; i++) {
        for (uint8_t c = 0; c < 3; c++) {
            frame[i][c] = lerp8by8(splash_frame[i][c], frame[i][c], t);
        }
    }
}

// --- QMK glue -------------------------------------------------------------------------------
// Kept in this file rather than in the keymap so every keymap gets the lighting behaviour, and a
// keymap that wants to change it still can through the _user hooks.

void keyboard_pre_init_kb(void) {
    sf_bootloader_check_stale_request();
    keyboard_pre_init_user();
}

void keyboard_post_init_kb(void) {
    sf_lighting_init();
    sf_host_init();
    splash_start(false);
    keyboard_post_init_user();
}

bool process_record_kb(uint16_t keycode, keyrecord_t *record) {
    if (record->event.pressed) sf_bootloader_jump_report_clear(); // the report has been seen
    if (!process_record_user(keycode, record)) return false;
    if (!sf_lighting_keycode(keycode, record)) return false;
    if (!sf_osu_keycode(keycode, record)) return false;
    if (record->event.pressed && sf_lighting_painting()) {
        uint8_t led = g_led_config.matrix_co[record->event.key.row][record->event.key.col];
        if (led != NO_LED && sf_lighting_paint_press(led)) return false; // paints instead of typing
    }
    return true;
}

static inline uint8_t dim(uint8_t v) {
    return (uint8_t)((uint16_t)v * sf_lighting_state()->brightness / 255u);
}

// A custom layer or a host frame is painted here, because QMK's effect slot is set to "none" for
// those. The two indicators go on top either way, so they stay visible whatever is underneath.
bool rgb_matrix_indicators_kb(void) {
    if (splash_render()) return true; // boot/osu! transition animation owns the frame first
    if (osu_active) {
        // osu! mode owns the LEDs: everything off except Esc white and the Halo effect on Z/X.
        // This runs after QMK's effect and replaces both it and any duckylight host/custom-layer
        // frame.
        paint_osu(255);
        return true;
    }
    if (!rgb_matrix_indicators_user()) return false;

    const sf_lighting_state_t *s = sf_lighting_state();
    if (s->mode != SF_MODE_HOST && s->layer != SF_LAYER_CM1 && s->layer != SF_LAYER_CM2 && s->effect == SF_EFFECT_OFF) {
        // SF_FRAME is only running because the volume OSD borrowed it; nothing is underneath. Clear
        // so the OSD sits on black rather than on whatever the previous effect left in the buffer.
        rgb_matrix_set_color_all(0, 0, 0);
    }
    if (s->mode == SF_MODE_HOST || s->layer == SF_LAYER_CM1 || s->layer == SF_LAYER_CM2) {
        uint8_t layer = s->mode == SF_MODE_HOST ? SF_LAYER_HOST : s->layer;
        for (uint8_t i = 0; i < SF_LED_COUNT; i++) {
            sf_rgb_t c = sf_lighting_layer_colour(layer, i);
            rgb_matrix_set_color(i, dim(c.r), dim(c.g), dim(c.b));
        }
    }
    uint8_t jump = sf_bootloader_jump_report();
    if (jump != SF_JUMP_OK) {
        // Fn+Esc did not reach the bootloader. Say which half failed rather than look like nothing
        // happened: red = the handshake word could not be written, blue = it was written and the
        // bootloader handed control back to us. Any key press clears the report.
        for (uint8_t i = 0; i < SF_LED_COUNT; i++)
            rgb_matrix_set_color(i, jump == SF_JUMP_WRITE_FAILED ? 255 : 0, 0,
                                 jump == SF_JUMP_WRITE_FAILED ? 0 : 255);
        return true;
    }
    if (host_keyboard_led_state().caps_lock) rgb_matrix_set_color(SF_LED_CAPS, 255, 255, 255);
    if (keymap_config.no_gui) rgb_matrix_set_color(SF_LED_GUI, 255, 0, 0);
    return true;
}

#endif /* SF_LIGHTING_HOST_TEST */
