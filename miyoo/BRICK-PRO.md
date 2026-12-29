# TrackerPals on the TrimUI Brick Pro (stock firmware)

The [handheld player](README.md), built for the TrimUI Brick Pro and drawn at
its full 1024x768. It runs as an app on the stock firmware, so nothing needs
flashing.

**Status:** tested in an ARM emulator, not yet on a real Brick Pro.

![Browser](docs/screenshots/brick-pro-browser.png)
![Now Playing](docs/screenshots/brick-pro-now-playing.png)
![Info](docs/screenshots/brick-pro-info.png)

## Install

1. Turn the Brick Pro off and put its SD card in your computer.
2. Unzip `TrackerPals-BrickPro.zip` and copy `Apps/TrackerPals` into the
   card's `Apps` folder, so you have `Apps/TrackerPals/launch.sh`.
3. Put music in a `Music` folder at the top of the card. Subfolders and zips
   are fine. `Media/Music` is read too.
4. Optional: add `Songlengths.md5` and the C64 ROMs, as in the
   [main README](README.md#install).
5. Put the card back, turn the Brick Pro on and open **Apps → TrackerPals**.

If it doesn't start or misbehaves, `Apps/TrackerPals/data/log.txt` says what
happened.

## Buttons

As in the [main README](README.md#buttons), with these differences:

- The left stick works like the D-pad.
- **Clicking either stick** turns the screen off while the music keeps
  playing. Any button wakes it.
- **Power** belongs to the firmware and probably puts the whole device to
  sleep, which stops the music.

## Bluetooth

Pair and connect the headset or speaker in the stock settings **before**
opening TrackerPals. The app picks its output when it starts, so if you
connect one later, quit and open it again.

## SID quality

The default is still the lightest SID engine, chosen on the slower Miyoo.
The Brick Pro may manage the accurate ones. In **Settings** (Y in the
browser), pick another SID engine, play a new SID tune, then return to
Settings: the line at the bottom shows the audio load. Under about 50% with
no new late buffers is comfortable.

## Build

Needs Python, `binutils-aarch64-linux-gnu`, CMake and Zig from PyPI:

```sh
pip install ziglang==0.14.1
make -C miyoo trimui      # build/TrackerPals-BrickPro.zip
```

Zig targets glibc 2.17, and everything but SDL2 is linked in statically. SDL2
comes from the firmware, because only that build has the TrimUI display
driver.

## How it fits the firmware

- The menu lists folders in `Apps/` that have a `config.json` and runs their
  `launch.sh`.
- Buttons are read from the input device the firmware calls `TRIMUI Player1`.
- Screen off sets the brightness to 0 through `/dev/disp` and puts the old
  value back.
- `launch.sh` sets `AUDIODEV=bluealsa` when a Bluetooth output is connected,
  and creates `/tmp/stay_awake` and `/tmp/stay_alive` against the idle timer.

The key codes, brightness calls and Bluetooth route come from open-source
Brick Pro projects: [spruceOS](https://github.com/spruceUI/spruceOS),
[NextUI](https://github.com/LoveRetro/NextUI) and
[Music-Player](https://github.com/nlkcodenew/Music-Player).
