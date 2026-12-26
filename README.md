# sf90-firmware

QMK firmware for the Ducky One 3 SF RGB (ISO, 68 keys, NUC1261SG4AE).

The keyboard port lives in `keyboards/ducky/one3/sf_rgb`. Host tests for the firmware logic
live in `tests/`.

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
