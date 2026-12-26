# sf90-firmware

QMK firmware for the Ducky One 3 SF RGB (ISO, 68 keys, NUC1261SG4AE).

The keyboard port lives in `keyboards/ducky/one3/sf_rgb`. Host tests for the firmware logic
live in `tests/`.

## Features

- **12 lighting effects**: Full Backlit, Wave, Color Cycle, Rain Drop, Ripple, Rainbow Reactive,
  Reactive, Halo, Breathe, Radar, Laser and Off. Effect, speed and brightness are controlled from
  the Fn layer; brightness is down-scaled smoothly all the way from 0 to 255.
- **Halo effect**: electric purple (`#BF00FF`) base. A key glows white for as long as it is held,
  then fades back to purple over the speed-controlled reactive window once released (quick taps
  still flash via QMK's hit tracker). Halo runs at full brightness.
- **osu! lighting mode**: LEDs off except Esc white and Halo on Z/X. Every key, Z and X included,
  keeps typing normally. Entering plays the boot ripple, fades to black, then eases the lights in;
  leaving crossfades smoothly back into the restored lighting. Debounce tightens from 15 ms to 1 ms
  while active. Toggled with `Super + O` (or `Fn + O` as fallback).
- **Two custom per-key layers** (CM1, CM2) with a paint mode: each press of a key steps that key
  through a 9-colour palette (off, red, orange, yellow, green, cyan, blue, violet, white) instead
  of typing. Paint mode turns off automatically when leaving the custom layers.
- **Firmware-side volume OSD**: a smooth 12-cell bar on the home row (A…L, ;, ', #) over a deep
  rose backdrop, with soft spill onto neighbouring keys. ±5 % per press, muted state shown in rose.
  Holding a volume key repeats at the host auto-repeat cadence (660 ms delay, 40 ms interval) and
  keeps the bar visible; holding mute keeps the rose bar without re-toggling. Works on any
  computer; a host program can sync the real mixer level over raw HID (`SET_VOLUME`, `0x0A`).
- **Persistent settings**: effect, speed, brightness, active layer and both custom layers are
  stored in a 6-slot CRC-32 ring in spare APROM, so a write cut short by an unplug never loses the
  previous state. Nothing writes flash except an explicit save (`Fn + S`).
- **Indicators**: Caps Lock shows white on the Caps key, Windows key lock shows red on the Win key.
  A failed bootloader jump reports itself (all red = handshake write failed, all blue = bootloader
  handed control back) and clears on the next key press.
- **Transitions**: an electric ripple splash runs on boot and when toggling osu! mode; the boot
  splash crossfades into the active effect, and entering osu! fades the ripple to black before
  easing Esc/Z/X in.
- **Low-latency input**: 1 ms USB polling, eager per-key debounce (15 ms normally, 1 ms in osu!
  mode), tight matrix scan timing, native NKRO.
- **Spacebar backlight**: the four extra under-spacebar LEDs mirror the spacebar switch LED at the
  driver level, so they follow every effect, layer and host frame while the logical key count
  stays 68.
- **Raw HID lighting protocol**: 32-byte reports, 68 logical LEDs, chunked frames (8 LEDs per
  report) with sequence checking, one-frame queue, 2 s host timeout falling back to the keyboard's
  own lighting. Commands: `GET_INFO`, `FRAME_CHUNK`, `FRAME_COMMIT`, `SET_MODE`, `SET_EFFECT`,
  `SAVE_STATE`, `SET_KEY`, `GET_STATE`, `SET_LAYER`, `SET_VOLUME`. USB ID `3233:5311`.

## Keymap

Base layer is the stock 65 % ISO layout. Hold **Fn** (right of right Ctrl) for layer 1.

### Lighting and mode controls

| Key | Action |
| --- | --- |
| `Fn + [` / `Fn + ]` | Previous / next lighting effect |
| `Fn + ,` / `Fn + .` | Effect slower / faster |
| `Fn + Up` / `Fn + Down` | Brighter / dimmer |
| `Fn + Z` | Select the effect layer |
| `Fn + X` / `Fn + C` | Select custom layer CM1 / CM2 |
| `Fn + V` | Toggle paint mode on the selected custom layer |
| `Fn + #` | Toggle lights off / restore the previous effect |
| `Fn + S` | Save lighting state to flash (the only flash write) |
| `Super + O` / `Fn + O` | Toggle osu! lighting mode |
| `Fn + Win` | Toggle Windows key lock (Win key lights red when locked) |

### Volume controls

| Key | Action |
| --- | --- |
| `Fn + Left` / `Fn + T` | Volume down (bar steps down 5 %; hold repeats) |
| `Fn + Right` / `Fn + Y` | Volume up (bar steps up 5 %; hold repeats) |
| `Fn + R` | Mute (toggles muted rose bar; hold keeps bar up) |

All three still send the normal consumer key to the host as well.

### Function and media keys

| Key | Action |
| --- | --- |
| `Fn + Esc` | Enter the LDROM bootloader |
| `Fn + 1` … `Fn + 0`, `-`, `=` | F1 … F12 |
| `Fn + Del` | Insert |
| `Fn + PgUp` / `Fn + PgDn` | Home / End |
| `Fn + Q` / `W` / `E` | Previous track / play-pause / next track |
| `Fn + I` | Scroll Lock |
| `Fn + P` | Print Screen |

## Build

Place or symlink `keyboards/ducky/one3/sf_rgb` into a QMK tree, then:

    qmk compile -kb ducky/one3/sf_rgb -km default

## Flash

Enter the Nuc126 LDROM bootloader by holding `D`+`L` while plugging the keyboard in
(`Fn`+`Esc` also triggers the jump while the firmware is running), then flash the built
`ducky_one3_sf_rgb_default.bin` with an ISP tool. Flashing erases saved lighting settings.

## Tests

    make -C tests/lighting
    make -C tests/host_rgb
    make -C tests/fmc
