# YUNZII AL65

A 65% keyboard with USB, Bluetooth and 2.4 GHz, on a GD32F303CB-like MCU.

This is the port of the vendor firmware (`keyboards/smart_kb16/mk650`) to
current QMK, written from scratch with QMK's own features (issue #13). It
is built in stages; this is stage 0, which only works over USB.

* Keyboard Maintainer: [cynagenautes](https://github.com/cynagenautes)
* Hardware Supported: YUNZII AL65
* Hardware Availability: YUNZII

Make example for this keyboard (after setting up your build environment):

    make yunzii/al65:default

Flashing example for this keyboard:

    make yunzii/al65:default:flash

See the [build environment setup](https://docs.qmk.fm/#/getting_started_build_tools) and the [make instructions](https://docs.qmk.fm/#/getting_started_make_guide) for more information. Brand new to QMK? Start with our [Complete Newbs Guide](https://docs.qmk.fm/#/newbs).

## Bootloader

* **Bootmagic reset**: set the mode switch to USB with the cable unplugged (this powers the keyboard off), then hold Esc while plugging in the USB cable
