# Phase 0: bring-up on the Pi

Do these once on the real hardware, in order. Each step has a check, so a
problem shows up before the app is in the way.

## 1. Screen and touch

HyperPixel 4.0 on Raspberry Pi OS Bookworm or Trixie: add this line under
`[all]` in `/boot/firmware/config.txt`, make sure I2C and SPI are **off**
(`sudo raspi-config` → Interface Options), and reboot:

```
dtoverlay=vc4-kms-dpi-hyperpixel4
```

The HyperPixel is a 480×800 portrait panel. trackerpals turns its picture
itself, so set `rotate = 90` (or `270` for the other way up) in
`~/.config/trackerpals/config.toml`. A landscape DSI screen needs no overlay
change on recent Pi OS and `rotate = 0`.

Check with the touch test (after `deploy/install.sh` has made `.venv`):

```
SDL_VIDEODRIVER=kmsdrm .venv/bin/python bringup/check_display.py --rotate 90
```

- It prints `driver=kmsdrm`. If it says the video driver is unavailable,
  pygame-ce's bundled SDL lacks KMS support on your system: install
  `libsdl2-dev` and run `.venv/bin/pip install --force-reinstall --no-binary pygame-ce pygame-ce`.
- The orange corner circles are at the corners of the picture.
- Green dots appear under your finger. If they are mirrored or swapped, try
  the other rotate value; if still off, add `touchscreen-swapped-x-y`,
  `touchscreen-inverted-x` or `touchscreen-inverted-y` to the overlay line
  (for example `dtoverlay=vc4-kms-dpi-hyperpixel4,touchscreen-inverted-x`).

## 2. Audio

```
./bringup/check_audio.sh
```

It lists outputs, then plays a MOD, a SID and an NSF test tone for 5 seconds
each. To use a different output, `wpctl set-default <id>`.

Bluetooth speaker, once, from a terminal:

```
bluetoothctl
  power on
  scan on            # wait for the speaker to appear
  pair  XX:XX:XX:XX:XX:XX
  trust XX:XX:XX:XX:XX:XX
  connect XX:XX:XX:XX:XX:XX
  quit
```

Then run `check_audio.sh` again; the speaker shows up as a PipeWire sink. If
the patterns run ahead of the sound, raise `visual_delay_ms` in the config.

## 3. Your files

Copy music into `~/Music`, or plug in a USB drive (it mounts read-only under
`/media/usb-<id>`). Then:

```
.venv/bin/python -m trackerpals scan     # indexes everything, prints counts
.venv/bin/python -m trackerpals formats  # what each engine accepts
```

Files with extensions no engine claims are skipped; send the list of those and
we'll decide which need a new engine.
