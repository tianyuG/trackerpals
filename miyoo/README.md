# TrackerPals on the Miyoo Mini Plus (Onion)

The same player also builds for the **TrimUI Brick Pro**: see
[BRICK-PRO.md](BRICK-PRO.md).

This folder holds the native C++ port of TrackerPals for the Miyoo Mini Plus
running [Onion](https://github.com/OnionUI/Onion). It builds two Onion apps:

- **TrackerPals**, the player: a D-pad file browser, Now Playing with pattern
  view and channel meters, ratings, play history, a queue, playlists and
  random play. It uses the same database layout as the Raspberry Pi version.
- **TrackerPals Bench**, the speed and hardware test used to pick the defaults
  (see [the benchmark](#trackerpals-bench) below).

![Browser](docs/screenshots/browser-folders.png)
![Now Playing](docs/screenshots/now-playing-mod.png)

## Formats

| Engine | Formats |
|---|---|
| libopenmpt 0.8 | MOD, XM, IT, S3M, MPTM, MTM, MED, OKT, 669, FAR, DBM, AMF, PTM, STM, ULT, DMF and the other libopenmpt formats |
| Game_Music_Emu 0.6.4 | NSF/NSFE, SPC, GBS, VGM/VGZ, GYM, HES, KSS, SAP, AY |
| libsidplayfp 2.16 | SID, PSID, RSID (each subsong is its own entry) |
| HivelyTracker replayer | AHX, HVL |
| ST-Sound | YM (YM2 to YM6) |
| dr_mp3 | MP3 (hidden until the Show setting allows it) |

Zip files open like folders: the browser lists what's inside, and the
database keeps each file in a zip as its own entry (for example
`.../collection.zip/Purple Motion/fishy.mod`). A tune is extracted to `/tmp`
when it plays.

VTX and AdLib formats (through AdPlug) are planned. Amiga custom formats
that need UADE and MSX-native formats are not.

## Install

1. Get `TrackerPals.zip`, from the thread or from the **miyoo** workflow run
   on GitHub (Actions → miyoo → the latest run → Artifacts).
2. Unzip it and copy the `App/TrackerPals` folder into `App/` on the SD card,
   so you have `/mnt/SDCARD/App/TrackerPals/launch.sh`.
3. Put your music in `/mnt/SDCARD/Media/Music/` or `/mnt/SDCARD/Music/`.
   Subfolders are fine; the browser shows them as they are.
4. Optional: copy `Songlengths.md5` from the HVSC `DOCUMENTS` folder into the
   `TrackerPals` folder, so SID tunes stop at their real length. Copy the C64
   ROMs into `TrackerPals/roms/` for the few RSID tunes that need them.
5. On the Miyoo, open **Apps → TrackerPals**.

The first start indexes the library in the background (the header says how
far it has got); you can browse and play while it runs. To index other
folders, add them as arguments on the `./trackerpals` line in `launch.sh`.

The database, settings and `log.txt` live in `TrackerPals/data/`. Delete that
folder to start over.

## Buttons

Everywhere: **Menu** asks to quit, **Power** turns the screen off (music keeps
playing; any button wakes it), Up / Down move, L1 / R1 page through lists.
The bottom line always lists what the buttons do on the current screen.

**Browser**

| Button | Does |
|---|---|
| A | Open the folder, or play the tune |
| B / Left | Go up a folder (Left also folds subsongs away) |
| Right | Show a file's subsongs |
| X | Tick tunes for the queue or a playlist; Y then opens the actions |
| Y | Menu: sort, show, random play from this folder, queue, playlists, library and database, settings |
| Select | Change the sort: A-Z, Z-A, recently played, least played |
| L2 | Change what's shown: trackers and chip only (the default), MP3 only, or all |
| R2 | Info about the highlighted tune, and the artist's notes |
| Start | Go to Now Playing |

**Now Playing**

| Button | Does |
|---|---|
| A | Pause or resume |
| Up / Down | Rate the tune, 1 to 5 stars (the menu clears it) |
| Left / Right | Seek 10 s back or forward (SID tunes can only go back to the start) |
| L1 / R1 | Previous or next tune in the queue |
| L2 / R2 | Previous or next subsong |
| Select | Next page of channels, for modules with more than fit |
| X | Queue |
| Y | Menu: info, artist notes, add to a playlist, clear the rating, stop random play, stop |
| B / Start | Back to the browser |

A green bracket around the progress bar marks the part that repeats, when the
tune loops back to somewhere other than its start.

**Info** (R2 in the browser, Y in Now Playing) has two pages; Left and Right
switch between them:

- **Info:** title, artist, format, the program it was made with, length, where
  it loops, file size, file date, date added, last played (and the plays before
  that), rating and folder. Date added is when TrackerPals first indexed the
  tune. Tunes indexed before this screen existed have no
  recorded date, and it says so.
- **Artist notes:** the text the artist left in the file, in its own layout.

![Artist notes](docs/screenshots/info-notes.png)

| Format | Artist notes | Loop point |
|---|---|---|
| MOD, XM, IT, S3M and other modules | Song message, instrument names, sample names | Yes |
| AHX, HVL | Instrument names | Yes |
| YM | Comment | Yes |
| VGM, VGZ, GYM, some SPC | Comment, ripper | When the file states it |
| NSF, GBS, HES, KSS, SAP, AY | Comment and ripper, when present | Rarely stated |
| SID | Comment, when present | No, the format has no place for it |
| MP3 | ID3 comment | No |

**Settings** (Y in the browser): the SID engine (reSID fast by default; the
accurate engines are too slow on this CPU), tracker interpolation (8-tap sinc
by default), screen-off delay, and how long tunes without an end play.

## Library and database

The database (`TrackerPals/data/trackerpals.db`) records every tune's path,
rating and last 10 plays. Ratings follow the file's contents, so they survive
renames and moves.

When a file is no longer on the card, it stays in the database marked
*missing*, with its ratings and history, so swapping collections on and off a
card loses nothing. **Library and database** (Y in the browser) shows the
counts and offers:

- **Rescan the library.**
- **Move missing files to the archive:** moves them, with ratings, history
  and last known paths, into `data/archive.db`, which keeps the main database
  small. Tunes still in a playlist or the queue stay. When an archived file
  turns up again (same contents, any path), its ratings and history come back.
- **Export paths of 4-5 star tunes**, **Export all ratings** (tab-separated:
  stars, path, subsong, title, format, and whether it is present, missing or
  archived) and **Export missing files.** Each writes a text file to
  `data/exports/`, archived tunes included.

## TrackerPals Bench

TrackerPals Bench answers three questions on the real device:

1. How fast can its CPU (two Cortex-A7 cores, 128 MB of RAM) render each format,
   and at which quality setting?
2. Does audio come out of the 3.5 mm jack and the speaker, and through which
   backend (SDL 1.2, or the SigmaStar `MI_AO` API directly)?
3. Do the buttons send the keys Onion's own apps expect?

Results on a Miyoo Mini Plus: SDL 1.2 audio hangs, `MI_AO` works, so the
player uses `MI_AO` only. libopenmpt with 8-tap sinc renders the heaviest IT
tested at 17.8x real time. SID is the hard case: reSIDfp manages about 1.1x
and reSID 1.25x, while reSID with fast sampling reaches about 3.8x, so that is
the player's default.

### Install the bench

1. Unzip `TrackerPalsBench.zip` and copy `App/TrackerPalsBench` into `App/` on
   the SD card.
2. Put some music in `/mnt/SDCARD/Media/Music/`, including your heaviest
   modules and a few SIDs.
3. On the Miyoo, open **Apps → TrackerPals Bench**.

The app also lists `/mnt/SDCARD/Music/` and three tiny test files in its own
`samples/` folder.

### Use the bench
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

#### The benchmark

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
(GCC 8.3, glibc 2.28), which also brings SDL 1.2, SDL_ttf and the `MI_*` headers:

```sh
curl -sSfL -o /tmp/tc.tar.xz \
  https://github.com/shauninman/miyoomini-toolchain-buildroot/releases/download/v0.0.3/miyoomini-toolchain.tar.xz
sudo tar xf /tmp/tc.tar.xz -C /opt
export PATH=/opt/miyoomini-toolchain/usr/bin:$PATH

make -C miyoo deps   # libopenmpt, GME, libsidplayfp, HivelyTracker, ST-Sound, dr_mp3, miniz, SQLite
make -C miyoo zip    # build/TrackerPals.zip and build/TrackerPalsBench.zip
```

The playback libraries, SQLite and libstdc++ are linked in statically. SDL
1.2, SDL_ttf and the `MI_*` libraries come from the device; `TrackerPals/lib`
carries fallback copies of SDL_ttf and FreeType from the toolchain, used only
if the device has none. GitHub Actions runs the same steps in
`.github/workflows/miyoo.yml`.

### Desktop build

To try the UI on a desktop, install `libsdl1.2-dev`, `libsdl-ttf2.0-dev`,
`libsqlite3-dev`, `libopenmpt-dev`, `libgme-dev` and `libsidplayfp-dev`, then
run `make -C miyoo desktop` (it also builds the HivelyTracker and ST-Sound
replayers for the host). Run it from `miyoo/` with
`TP_FONTS=app/TrackerPals/fonts build/trackerpals-desktop ~/Music`. The keyboard
stands in for the buttons: Space is A, Left Ctrl is B, Left Shift is X, Left
Alt is Y, E and T are L1 and R1, Tab and Backspace are L2 and R2, Right Ctrl is
Select, Return is Start and Esc is Menu.

`python miyoo/tools/screenshots.py` regenerates `docs/screenshots/` from a
made-up demo library.

## Porting to other handhelds

The engines, database, library and zip layer, player and screens are plain
C++17. The device-specific parts are `src/audio_out.cpp`, `src/gfx.cpp`,
`src/ui.cpp` and, for the TrimUI Brick Pro, `src/pad.cpp`:

- `TP_DEVICE` and `TP_HAVE_MIAO`: Miyoo Mini Plus, SDL 1.2 and `MI_AO`.
- `TP_SDL2`: SDL2 video and audio. The 640x480 layout is drawn at the
  screen's own resolution.
- `TP_TRIMUI`: the Brick Pro's buttons, backlight and battery.

A Linux handheld with SDL2 (Knulli, muOS, ROCKNIX) can start from `TP_SDL2`
and needs its own buttons, backlight and launcher.

## How it fits Onion

- Onion lists any folder in `/mnt/SDCARD/App/` that has a `config.json`, and
  runs its `launch.sh` after MainUI exits. Onion brings MainUI back afterwards.
- `launch.sh` stops Onion's `audioserver` first, using Onion's own
  `stop_audioserver.sh`, the way Onion's GMU music player package does, and
  touches `/tmp/stay_awake` so the device doesn't sleep while music plays.
- Screen off uses the same backlight GPIO and PWM steps as Onion's
  `display_setScreen`. The battery level comes from Onion's `/tmp/percBat`.
- Button mapping follows Onion's `src/common/system/keymap_sw.h`.
