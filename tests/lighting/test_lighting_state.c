// Copyright 2026 Liohtml (@Liohtml)
// SPDX-License-Identifier: GPL-2.0-or-later
// Host test for the lighting state machine. The flash accessors come from the same RAM-backed fake
// as tests/fmc, so save and load really round-trip through the slot ring.
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "fmc.h"
#include "lighting.h"
#include "sf_osu.h"
#include "sf_volume.h"

// --- fake flash, same behaviour as tests/fmc -------------------------------------------------
#define FAKE_WORDS (SF_SLOT_SIZE * SF_SLOT_COUNT / 4)
static uint32_t fake[FAKE_WORDS];

static uint32_t *fake_at(uint32_t addr) {
    assert(addr >= SF_SLOT_BASE && addr + 4 <= SF_SLOT_BASE + SF_SLOT_SIZE * SF_SLOT_COUNT);
    return &fake[(addr - SF_SLOT_BASE) / 4];
}
uint32_t sf_fmc_read_word(uint32_t addr) {
    return *fake_at(addr);
}
bool sf_fmc_program_word(uint32_t addr, uint32_t data) {
    uint32_t *w = fake_at(addr);
    if ((*w & data) != data) return false;
    *w = data;
    return true;
}
bool sf_fmc_erase_page(uint32_t addr) {
    memset(fake_at(addr), 0xFF, SF_SLOT_SIZE);
    return true;
}

// --- RGB Matrix stand-ins ---------------------------------------------------------------------
static uint8_t stub_mode, stub_speed, stub_val;
void rgb_matrix_mode_noeeprom(uint8_t mode) {
    stub_mode = mode;
}
void rgb_matrix_set_speed_noeeprom(uint8_t speed) {
    stub_speed = speed;
}
void rgb_matrix_sethsv_noeeprom(uint8_t h, uint8_t s, uint8_t v) {
    (void)h;
    (void)s;
    stub_val = v;
}
void rgb_matrix_set_color(int index, uint8_t r, uint8_t g, uint8_t b) {
    (void)index;
    (void)r;
    (void)g;
    (void)b;
}
void rgb_matrix_set_color_all(uint8_t r, uint8_t g, uint8_t b) {
    (void)r;
    (void)g;
    (void)b;
}
uint8_t rgb_matrix_get_mode(void) {
    return stub_mode;
}
uint8_t rgb_matrix_get_speed(void) {
    return stub_speed;
}
uint8_t rgb_matrix_get_val(void) {
    return stub_val;
}

// --- fake keyboard modifiers for sf_osu.c ----------------------------------------------------
static uint8_t test_mods;
uint8_t get_mods(void) {
    return test_mods;
}

static keyrecord_t press_record = {{true}};
static keyrecord_t release_record = {{false}};

static int checks;
#define CHECK(cond)                                                \
    do {                                                           \
        checks++;                                                  \
        if (!(cond)) {                                             \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            return 1;                                              \
        }                                                          \
    } while (0)

static int test_brightness_is_clamped_to_ceiling(void) {
    sf_lighting_set_brightness(255);
    CHECK(sf_lighting_state()->brightness <= SF_BRIGHTNESS_MAX);
    return 0;
}

static int test_effect_wraps_at_both_ends(void) {
    sf_lighting_set_effect(0, 4);
    sf_lighting_prev_effect();
    CHECK(sf_lighting_state()->effect == SF_EFFECT_COUNT - 1);
    sf_lighting_next_effect();
    CHECK(sf_lighting_state()->effect == 0);
    return 0;
}

static int test_paint_key_only_affects_selected_custom_layer(void) {
    sf_lighting_select_layer(1);
    sf_lighting_paint_key(3, 1, 2, 3);
    sf_lighting_select_layer(2);
    CHECK(sf_lighting_layer_colour(2, 3).r == 0);
    CHECK(sf_lighting_layer_colour(1, 3).r == 1);
    CHECK(sf_lighting_layer_colour(1, 3).g == 2);
    CHECK(sf_lighting_layer_colour(1, 3).b == 3);
    return 0;
}

static int test_unknown_keycode_is_not_swallowed(void) {
    CHECK(sf_lighting_keycode(KC_A, &press_record) == true); // true = let QMK handle it
    return 0;
}

static int test_save_then_load_round_trips_state(void) {
    sf_lighting_set_effect(5, 3);
    sf_lighting_save();
    sf_settings_t s;
    CHECK(sf_settings_load(&s));
    CHECK(s.effect == 5);
    CHECK(s.speed == 3);
    return 0;
}

static int test_own_keycode_is_swallowed(void) {
    CHECK(sf_lighting_keycode(SF_EFFECT_NEXT, &press_record) == false);
    return 0;
}

static int test_light_off_is_its_own_effect_and_comes_back(void) {
    sf_lighting_set_effect(3, 5);
    sf_lighting_keycode(SF_LIGHT_OFF, &press_record);
    CHECK(sf_lighting_state()->effect == SF_EFFECT_OFF);
    sf_lighting_keycode(SF_LIGHT_OFF, &press_record);
    CHECK(sf_lighting_state()->effect == 3);
    return 0;
}

static int test_saved_state_survives_a_restart(void) {
    sf_lighting_select_layer(1);
    sf_lighting_paint_key(7, 10, 20, 30);
    sf_lighting_set_brightness(SF_BRIGHTNESS_MAX);
    sf_lighting_save();
    sf_lighting_init(); // as after replugging: load whatever is in flash
    CHECK(sf_lighting_state()->layer == 1);
    CHECK(sf_lighting_state()->brightness == SF_BRIGHTNESS_MAX);
    CHECK(sf_lighting_layer_colour(1, 7).g == 20);
    return 0;
}

// The PC's lighting is a passing condition, not a saved preference. Saving while it paints must not
// leave a keyboard that comes back dark with an empty host frame and no way out.
static int test_defaults_are_halo_at_full_brightness(void) {
    CHECK(sf_lighting_state()->effect == SF_EFFECT_HALO);
    CHECK(sf_lighting_state()->speed == 255);
    CHECK(sf_lighting_state()->brightness == 255);
    CHECK(stub_mode == RGB_MATRIX_CUSTOM_SF_HALO);
    return 0;
}

static int test_osu_toggle_only_changes_lighting_override(void) {
    sf_lighting_set_effect(SF_EFFECT_BREATHE, 64);
    sf_lighting_keycode(SF_OSU_TOGGLE, &press_record);
    CHECK(sf_osu_active());
    CHECK(sf_lighting_state()->effect == SF_EFFECT_BREATHE);
    CHECK(stub_mode == RGB_MATRIX_CUSTOM_SF_FRAME); // indicators own the frame
    sf_lighting_keycode(SF_OSU_TOGGLE, &press_record);
    CHECK(!sf_osu_active());
    CHECK(sf_lighting_state()->effect == SF_EFFECT_BREATHE);
    CHECK(stub_mode == RGB_MATRIX_BREATHING); // underlying effect restored
    return 0;
}

static int test_super_o_toggles_and_is_swallowed(void) {
    test_mods = MOD_MASK_GUI;
    CHECK(sf_osu_keycode(KC_O, &press_record) == false);
    CHECK(sf_osu_active());
    CHECK(sf_osu_keycode(KC_O, &release_record) == false);
    test_mods = 0;
    CHECK(sf_osu_keycode(KC_O, &press_record) == true); // plain O still types
    CHECK(sf_osu_active());
    CHECK(sf_osu_keycode(KC_O, &release_record) == true);
    test_mods = MOD_MASK_GUI;
    CHECK(sf_osu_keycode(KC_O, &press_record) == false);
    CHECK(!sf_osu_active());
    CHECK(sf_osu_keycode(KC_O, &release_record) == false);
    return 0;
}

static int test_osu_zx_type_normally(void) {
    sf_osu_toggle();
    CHECK(sf_osu_active());
    // osu! mode never multiplies or consumes Z/X presses: both press and release pass straight
    // through to QMK, one report each, exactly like outside osu! mode.
    CHECK(sf_osu_keycode(KC_Z, &press_record) == true);
    CHECK(sf_osu_keycode(KC_Z, &release_record) == true);
    CHECK(sf_osu_keycode(KC_X, &press_record) == true);
    CHECK(sf_osu_keycode(KC_X, &release_record) == true);
    sf_osu_toggle();
    CHECK(!sf_osu_active());
    CHECK(sf_osu_keycode(KC_Z, &press_record) == true);
    CHECK(sf_osu_keycode(KC_Z, &release_record) == true);
    return 0;
}

static int test_host_mode_is_never_persisted(void) {
    sf_lighting_set_mode(SF_MODE_HOST);
    sf_rgb_t red = {255, 0, 0};
    sf_lighting_host_frame(0, 1, &red);
    sf_lighting_save();

    sf_lighting_init(); // as after a replug
    CHECK(sf_lighting_state()->mode == SF_MODE_DEVICE);
    CHECK(sf_lighting_state()->effect < SF_EFFECT_COUNT);
    return 0;
}

// --- volume OSD ------------------------------------------------------------------------------
static uint8_t vol_src[SF_LED_COUNT][3];
static uint8_t vol_dst[SF_LED_COUNT][3];

// Run the OSD clock at roughly 60 fps until it has gone dark again.
static int volume_settle(uint32_t *t_ms, uint32_t step_ms, uint32_t limit_ms) {
    for (uint32_t done = 0; done <= limit_ms; done += step_ms) {
        *t_ms += step_ms;
        sf_volume_blend(vol_src, vol_dst, *t_ms);
        if (!sf_volume_active()) return 1;
    }
    return !sf_volume_active();
}

static int test_volume_key_triggers_osd_and_still_reaches_the_pc(void) {
    CHECK(!sf_volume_active());
    CHECK(sf_volume_target_percent() == 50 && !sf_volume_muted());
    CHECK(sf_lighting_keycode(KC_VOLU, &press_record) == true); // consumer key still goes out
    CHECK(sf_volume_active());
    CHECK(sf_volume_target_percent() == 55);
    CHECK(sf_lighting_keycode(KC_VOLU, &release_record) == true);
    CHECK(sf_lighting_keycode(KC_VOLD, &press_record) == true);
    CHECK(sf_volume_target_percent() == 50);
    CHECK(sf_lighting_keycode(KC_VOLD, &release_record) == true);
    CHECK(sf_lighting_keycode(KC_MUTE, &press_record) == true);
    CHECK(sf_volume_muted());
    CHECK(sf_lighting_keycode(KC_MUTE, &release_record) == true);
    for (int i = 0; i < 25; i++) sf_volume_key(SF_VOL_DOWN); // clamps at 0
    CHECK(sf_volume_target_percent() == 0);
    for (int i = 0; i < 30; i++) sf_volume_key(SF_VOL_UP); // clamps at 100
    CHECK(sf_volume_target_percent() == 100);
    return 0;
}

static int test_volume_osd_dims_sweeps_holds_and_drains(void) {
    memset(vol_src, 64, sizeof(vol_src)); // a grey effect frame to dim
    uint32_t t = 0;
    sf_volume_key(SF_VOL_UP); // 55 %
    CHECK(sf_volume_blend(vol_src, vol_dst, t) == false); // anchor the clock, not visible yet
    CHECK(sf_volume_blend(vol_src, vol_dst, t) == false); // same millisecond: still nothing

    uint8_t last_alpha = 0;
    uint8_t last_level = 0;
    for (int i = 0; i < 30; i++) { // 480 ms of fade-in and fill
        t += 16;
        CHECK(sf_volume_blend(vol_src, vol_dst, t));
        const uint8_t a = sf_volume_alpha(), l = sf_volume_level_percent();
        CHECK(a > 0 && a >= last_alpha);
        CHECK(l >= last_level);
        last_alpha = a;
        last_level = l;
    }
    CHECK(sf_volume_alpha() >= 250);
    CHECK(sf_volume_level_percent() == 55);
    // Whole-frame fade: a far-off background LED (ESC, 0) is a deep, dark rose, not the grey.
    CHECK(vol_dst[0][0] < vol_src[0][0]);
    CHECK(vol_dst[0][0] <= 16);
    CHECK(vol_dst[0][1] <= 4);
    // Six full cells plus a soft seventh for 55 %.
    CHECK(vol_dst[30][0] >= 245 && vol_dst[30][1] >= 240 && vol_dst[30][2] >= 245);
    CHECK(vol_dst[35][1] >= 240);
    CHECK(vol_dst[36][1] > 60 && vol_dst[36][1] < 220); // partial cell on the leading edge
    CHECK(vol_dst[37][1] < 40);                            // beyond the fill: only the track
    // Unlit bar cells show the dark rose track, not the dimmed background.
    CHECK(vol_dst[41][0] >= 35 && vol_dst[41][0] <= 55);
    CHECK(vol_dst[41][1] <= 20);
    // The lit cells spill a faint pink glow onto the rows above and below (LED 16 sits above A,
    // LED 47 below S), brighter than a far LED in the same dimmed frame.
    CHECK(vol_dst[16][0] >= vol_dst[0][0] + 5);
    CHECK(vol_dst[47][0] >= vol_dst[0][0] + 5);

    // Hold, then drain the bar and fade the frame back out.
    for (int i = 0; i < 20; i++) { // 320 ms: still inside the 820 ms hold
        t += 16;
        CHECK(sf_volume_blend(vol_src, vol_dst, t));
    }
    CHECK(sf_volume_alpha() >= 250);
    CHECK(sf_volume_level_percent() == 55);
    t += 16;
    CHECK(sf_volume_blend(vol_src, vol_dst, t) == true); // 816 ms: last frame of the hold
    t += 16;
    CHECK(sf_volume_blend(vol_src, vol_dst, t) == true); // hold over: fade-out starts
    CHECK(sf_volume_alpha() < 255);
    uint8_t draining = sf_volume_level_percent();
    for (int i = 0; i < 10; i++) {
        t += 16;
        sf_volume_blend(vol_src, vol_dst, t);
    }
    CHECK(sf_volume_level_percent() < draining);
    CHECK(volume_settle(&t, 16, 4000));
    CHECK(!sf_volume_active());
    CHECK(sf_volume_alpha() == 0);
    CHECK(sf_volume_level_percent() == 0);
    // A fresh press starts over: nothing visible until the clock moves, and the bar sweeps up from
    // empty rather than snapping to the stored target.
    sf_volume_key(SF_VOL_UP);
    CHECK(sf_volume_blend(vol_src, vol_dst, t) == false); // anchor frame
    t += 16;
    CHECK(sf_volume_blend(vol_src, vol_dst, t));
    const uint8_t early = sf_volume_level_percent();
    CHECK(early > 0 && early < 35);
    return 0;
}

static int test_volume_muted_uses_the_soft_rose_bar(void) {
    memset(vol_src, 0, sizeof(vol_src));
    uint32_t t = 0;
    sf_volume_key(SF_VOL_DOWN); // 45 %: five full cells and a bit
    sf_volume_key(SF_VOL_MUTE);
    CHECK(sf_volume_muted());
    for (int i = 0; i < 30; i++) {
        t += 16;
        sf_volume_blend(vol_src, vol_dst, t);
    }
    CHECK(sf_volume_alpha() >= 250);
    CHECK(vol_dst[30][0] >= 245);
    CHECK(vol_dst[30][1] >= 105 && vol_dst[30][1] <= 140); // STROKE_MUTE green, not white
    CHECK(vol_dst[30][2] >= 145 && vol_dst[30][2] <= 185);
    return 0;
}

static int test_volume_host_sync_updates_without_restarting_the_bar(void) {
    memset(vol_src, 32, sizeof(vol_src));
    uint32_t t = 0;

    // A plain sync while hidden teaches the keyboard the real mixer state and leaves it hidden.
    sf_volume_set(35, true, false);
    CHECK(!sf_volume_active());
    CHECK(sf_volume_target_percent() == 35);
    CHECK(sf_volume_muted());

    // The next key steps from that real level; mute toggles off on its own press.
    sf_volume_key(SF_VOL_UP);
    CHECK(sf_volume_target_percent() == 40);
    CHECK(sf_volume_active());
    for (int i = 0; i < 30; i++) {
        t += 16;
        sf_volume_blend(vol_src, vol_dst, t);
    }
    CHECK(sf_volume_alpha() >= 250);
    CHECK(sf_volume_level_percent() == 40);

    // The sync after the OS has applied the step corrects the level in place: no new hold, the
    // alpha does not restart, and the bar eases to the reported value and muted look.
    sf_volume_set(35, true, false);
    CHECK(sf_volume_active());
    CHECK(sf_volume_alpha() >= 250);
    for (int i = 0; i < 10; i++) {
        t += 16;
        sf_volume_blend(vol_src, vol_dst, t);
    }
    CHECK(sf_volume_level_percent() == 35);
    CHECK(vol_dst[30][1] >= 105 && vol_dst[30][1] <= 140); // muted stroke

    // show=true pops the OSD from hidden and sweeps up from empty, exactly like a key press.
    sf_volume_reset();
    memset(vol_src, 0, sizeof(vol_src));
    t = 0;
    sf_volume_set(80, false, true);
    CHECK(sf_volume_active());
    CHECK(sf_volume_target_percent() == 80);
    CHECK(!sf_volume_muted());
    CHECK(sf_volume_blend(vol_src, vol_dst, t) == false); // anchor
    for (int i = 0; i < 40; i++) {
        t += 16;
        sf_volume_blend(vol_src, vol_dst, t);
    }
    CHECK(sf_volume_alpha() >= 250);
    CHECK(sf_volume_level_percent() == 80);
    CHECK(vol_dst[38][1] >= 240); // 80 % = 9.6 cells: the tenth cell is nearly full
    return 0;
}

static int test_volume_held_key_repeats_and_stays_visible(void) {
    uint32_t t = 0;
    CHECK(!sf_volume_active());
    CHECK(sf_lighting_keycode(KC_VOLU, &press_record) == true);
    CHECK(sf_volume_target_percent() == 55); // the press itself steps once
    CHECK(sf_volume_blend(vol_src, vol_dst, t) == false); // anchor the clock
    for (int i = 0; i < 37; i++) { // 592 ms: inside the 660 ms auto-repeat delay
        t += 16;
        sf_volume_blend(vol_src, vol_dst, t);
    }
    CHECK(sf_volume_target_percent() == 55);
    for (int i = 0; i < 100; i++) { // 1600 ms more: host auto-repeat cadence steps the level
        t += 16;
        sf_volume_blend(vol_src, vol_dst, t);
    }
    CHECK(sf_volume_target_percent() > 55);
    CHECK(sf_volume_active()); // held past the 820 ms hold window, still fully up
    CHECK(sf_volume_alpha() >= 250);

    CHECK(sf_lighting_keycode(KC_VOLU, &release_record) == true);
    const uint8_t held_target = sf_volume_target_percent();
    for (int i = 0; i < 25; i++) { // 400 ms after release: no more steps, hold continues
        t += 16;
        sf_volume_blend(vol_src, vol_dst, t);
    }
    CHECK(sf_volume_target_percent() == held_target);
    CHECK(sf_volume_active());
    CHECK(volume_settle(&t, 16, 6000)); // and then the normal fade-out finishes
    CHECK(!sf_volume_active());
    CHECK(sf_volume_target_percent() == held_target);
    return 0;
}

static int test_volume_held_mute_stays_visible_without_retoggling(void) {
    uint32_t t = 0;
    CHECK(sf_lighting_keycode(KC_MUTE, &press_record) == true);
    CHECK(sf_volume_muted());
    for (int i = 0; i < 200; i++) { // >3 s held: mute must not flip back and forth
        t += 16;
        sf_volume_blend(vol_src, vol_dst, t);
    }
    CHECK(sf_volume_muted());
    CHECK(sf_volume_active());
    CHECK(sf_volume_alpha() >= 250);
    CHECK(sf_lighting_keycode(KC_MUTE, &release_record) == true);
    CHECK(volume_settle(&t, 16, 6000));
    CHECK(!sf_volume_active());
    CHECK(sf_volume_muted());
    // The next physical press toggles back as usual.
    CHECK(sf_lighting_keycode(KC_MUTE, &press_record) == true);
    CHECK(!sf_volume_muted());
    return 0;
}

// The OSD is drawn by the LED driver over whatever frame is flushed. With the effect off QMK
// stops rendering, so the lighting layer lends it SF_FRAME while the bar is up and takes it back
// afterwards; a running effect is left alone so it keeps animating under the dimmed overlay.
static int test_volume_osd_works_with_the_light_effect_off(void) {
    sf_lighting_set_effect(SF_EFFECT_OFF, 42);
    CHECK(stub_mode == RGB_MATRIX_NONE);
    CHECK(sf_lighting_keycode(KC_VOLU, &press_record) == true);
    CHECK(sf_lighting_keycode(KC_VOLU, &release_record) == true);
    CHECK(stub_mode == RGB_MATRIX_CUSTOM_SF_FRAME);
    CHECK(sf_volume_active());

    memset(vol_src, 64, sizeof(vol_src));
    uint32_t t = 0;
    CHECK(volume_settle(&t, 16, 4000));
    CHECK(!sf_volume_active());
    sf_lighting_tick();
    CHECK(stub_mode == RGB_MATRIX_NONE); // OFF again
    CHECK(sf_lighting_state()->effect == SF_EFFECT_OFF);

    // With a normal effect selected, a volume key neither switches mode nor resets the effect.
    sf_lighting_set_effect(SF_EFFECT_BREATHE, 77);
    CHECK(stub_mode == RGB_MATRIX_BREATHING);
    CHECK(sf_lighting_keycode(KC_VOLD, &press_record) == true);
    CHECK(sf_lighting_keycode(KC_VOLD, &release_record) == true);
    CHECK(stub_mode == RGB_MATRIX_BREATHING);
    CHECK(sf_volume_active());
    volume_settle(&t, 16, 4000);
    sf_lighting_tick();
    CHECK(stub_mode == RGB_MATRIX_BREATHING);
    return 0;
}

int main(void) {
    struct {
        const char *name;
        int (*fn)(void);
    } tests[] = {
        {"brightness_is_clamped_to_ceiling", test_brightness_is_clamped_to_ceiling},
        {"effect_wraps_at_both_ends", test_effect_wraps_at_both_ends},
        {"paint_key_only_affects_selected_custom_layer", test_paint_key_only_affects_selected_custom_layer},
        {"unknown_keycode_is_not_swallowed", test_unknown_keycode_is_not_swallowed},
        {"save_then_load_round_trips_state", test_save_then_load_round_trips_state},
        {"own_keycode_is_swallowed", test_own_keycode_is_swallowed},
        {"light_off_is_its_own_effect_and_comes_back", test_light_off_is_its_own_effect_and_comes_back},
        {"saved_state_survives_a_restart", test_saved_state_survives_a_restart},
        {"defaults_are_halo_at_full_brightness", test_defaults_are_halo_at_full_brightness},
        {"osu_toggle_only_changes_lighting_override", test_osu_toggle_only_changes_lighting_override},
        {"super_o_toggles_and_is_swallowed", test_super_o_toggles_and_is_swallowed},
        {"osu_zx_type_normally", test_osu_zx_type_normally},
        {"host_mode_is_never_persisted", test_host_mode_is_never_persisted},
        {"volume_key_triggers_osd_and_still_reaches_the_pc", test_volume_key_triggers_osd_and_still_reaches_the_pc},
        {"volume_held_key_repeats_and_stays_visible", test_volume_held_key_repeats_and_stays_visible},
        {"volume_held_mute_stays_visible_without_retoggling", test_volume_held_mute_stays_visible_without_retoggling},
        {"volume_osd_dims_sweeps_holds_and_drains", test_volume_osd_dims_sweeps_holds_and_drains},
        {"volume_muted_uses_the_soft_rose_bar", test_volume_muted_uses_the_soft_rose_bar},
        {"volume_host_sync_updates_without_restarting_the_bar", test_volume_host_sync_updates_without_restarting_the_bar},
        {"volume_osd_works_with_the_light_effect_off", test_volume_osd_works_with_the_light_effect_off},
    };
    int failed = 0;
    for (size_t i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
        memset(fake, 0xFF, sizeof(fake)); // erased flash: every test starts from defaults
        sf_lighting_init();
        test_mods = 0;
        checks = 0;
        if (tests[i].fn()) {
            printf("  FAILED  %s\n", tests[i].name);
            failed++;
        } else {
            printf("  ok      %s (%d checks)\n", tests[i].name, checks);
        }
    }
    printf("%s: %zu tests, %d failed\n", failed ? "FAIL" : "PASS", sizeof(tests) / sizeof(tests[0]), failed);
    return failed != 0;
}
