# Ducky One 3 SF RGB (ISO)

65 % ISO, 68 keys, NUC1261SG4AE. Matrix, LED chain and key table were derived from the shipped
firmware.

* Keyboard Maintainer: monoyuh
* Hardware Supported: Ducky One 3 SF RGB, ISO layout, shipped firmware `DK-V1.16-251110`
* Hardware Availability: <https://ducky.global/products/one-3-rgb>

Build with:

    qmk compile -kb ducky/one3/sf_rgb -km default

## Flashing

Hold `D`+`L` while plugging the board in to enter its LDROM bootloader, then flash the built
binary with the Nuvoton ISP tool. Keep the boot configuration in `CONFIG0` and `CONFIG1` intact.
