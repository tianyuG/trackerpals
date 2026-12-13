# TrackerPals on the Miyoo Mini Plus (Onion)

This folder holds the native C++ port for the Miyoo Mini Plus running
[Onion](https://github.com/OnionUI/Onion). The first piece is **TrackerPals
Bench**, a test app that answers three questions on the real device before the
full player is built:

1. How fast can its CPU (two Cortex-A7 cores, 128 MB of RAM) render each format,
   and at which quality setting?
2. Does audio come out of the 3.5 mm jack and the speaker, and through which
   backend (SDL 1.2, or the SigmaStar `MI_AO` API directly)?
3. Do the buttons send the keys Onion's own apps expect?

## Install

1. Get `TrackerPalsBench.zip`, either from the thread or from the **miyoo**
   workflow run on GitHub (Actions → miyoo → the latest run → Artifacts).
2. Unzip it. Copy the `App/TrackerPalsBench` folder into `App/` on the SD card,
   so you have `/mnt/SDCARD/App/TrackerPalsBench/launch.sh`.
3. Put some of your music in `/mnt/SDCARD/Media/Music/` (subfolders are fine).
   Include the heaviest modules you have: big IT and XM files with lots of
   channels, and a few SIDs, especially 2SID and 3SID tunes.
4. On the Miyoo, open **Apps → TrackerPals Bench**.

The app also lists `/mnt/SDCARD/Music/` and three tiny test files in its own
`samples/` folder.

## Use

| Button | Does |
|---|---|
| Up / Down, L1 / R1 | Move through the list, a page at a time with L1 / R1 |
| A | Play the selected file |
| Left / Right | While playing, step through the quality settings |
| X | Switch the audio output between SDL and MI_AO |
| B | Stop playback, or cancel the benchmark |
| Y | Run the benchmark |
| Select | Show or hide the results and log |
| Menu | Quit |

While a file plays, the panel shows:

- **load**: how much of one CPU core the engine needs to keep up. Under 50% is
  comfortable, and 80% or more will stutter once the real UI is drawing too.
- **peak**: the worst single buffer.
- **late**: how many buffers arrived late. Anything above 0 while nothing else
  is happening means audible gaps.

The bottom line names every button you press, with its SDL key code.

### The benchmark

**Y** picks the three largest files of each extension and renders 10 seconds
of each one with every quality setting, as fast as it can. It reports the speed
as seconds of audio per second of CPU:

- **OK**, 2.0x or more: fine with the UI running.
- **TIGHT**, 1.25x to 2.0x: plays, but there's little room to spare.
- **SLOW**, under 1.25x: will stutter.

The quality settings are:

- **Tracker modules (libopenmpt):** 8-tap sinc (the default, as on the Pi),
  cubic, linear, and none.
- **SID (libsidplayfp):** reSIDfp (accurate, as on the Pi), reSIDfp with fast
  sampling, the older reSID engine, and reSID with fast sampling.
- **Console formats (Game_Music_Emu):** NSF, SPC, VGM, GBS and the rest have one
  setting.

The results are saved to `results.txt` in the app folder. Send that file back,
along with `log.txt` if anything failed.

## Build

The device build uses the [Miyoo Mini toolchain](https://github.com/shauninman/miyoomini-toolchain-buildroot)
(GCC 8.3, glibc 2.28), which also brings SDL 1.2 and the `MI_*` headers:

```sh
curl -sSfL -o /tmp/tc.tar.xz \
  https://github.com/shauninman/miyoomini-toolchain-buildroot/releases/download/v0.0.3/miyoomini-toolchain.tar.xz
sudo tar xf /tmp/tc.tar.xz -C /opt
export PATH=/opt/miyoomini-toolchain/usr/bin:$PATH

make -C miyoo deps   # libopenmpt, Game_Music_Emu, libsidplayfp as static libraries
make -C miyoo zip    # build/App/TrackerPalsBench and build/TrackerPalsBench.zip
```

The playback libraries and libstdc++ are linked in statically. SDL 1.2 and the
`MI_*` libraries come from the device. GitHub Actions runs the same steps in
`.github/workflows/miyoo.yml`.

To try the app on a desktop, install `libsdl1.2-dev`, `libopenmpt-dev`,
`libgme-dev` and `libsidplayfp-dev`, then run `make -C miyoo desktop`. The
keyboard stands in for the buttons: Space is A, Left Ctrl is B, Left Shift is X,
Left Alt is Y, Right Ctrl is Select and Esc is Menu. Pass music folders as
arguments.

## How it fits Onion

- Onion lists any folder in `/mnt/SDCARD/App/` that has a `config.json`, and
  runs its `launch.sh` after MainUI exits. Onion brings MainUI back afterwards.
- `launch.sh` stops Onion's `audioserver` first, using Onion's own
  `stop_audioserver.sh`, the way Onion's GMU music player package does.
- Button mapping follows Onion's `src/common/system/keymap_sw.h`.
