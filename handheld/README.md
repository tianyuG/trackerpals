# TrackerPals on the TrimUI Brick Pro (stock firmware)

The native C++ handheld player, drawn at the Brick Pro's full 1024x768: a
D-pad file browser, Now Playing with pattern view and channel meters, ratings,
play history, a queue, playlists and random play. It runs as an app on the
stock firmware, so nothing needs flashing, and uses the same database layout
as the Raspberry Pi version.

![Browser](docs/screenshots/browser-folders.png)
![Now Playing](docs/screenshots/now-playing-mod.png)
![Info](docs/screenshots/info.png)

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

Console rips often come with an `.m3u` that names their tracks. Keep it in the
same folder or zip as the music file: TrackerPals then lists only those tracks,
with their names, lengths and loops. An HES or KSS file without one always
shows 256 tracks, because the file can't say which numbers hold music.

VTX and AdLib formats (through AdPlug) are planned. Amiga custom formats
that need UADE and MSX-native formats are not.

## Install

1. Turn the Brick Pro off and put its SD card in your computer.
2. Unzip `TrackerPals-BrickPro.zip` and copy `Apps/TrackerPals` into the
   card's `Apps` folder, so you have `Apps/TrackerPals/launch.sh`.
3. Put music in a `Music` folder at the top of the card. Subfolders and zips
   are fine. `Media/Music` is read too.
4. Optional: copy `Songlengths.md5` from the HVSC `DOCUMENTS` folder into
   `Apps/TrackerPals`, so SID tunes stop at their real length. Copy the C64
   ROMs into `Apps/TrackerPals/roms/` for the few RSID tunes that need them.
5. Put the card back, turn the Brick Pro on and open **Apps → TrackerPals**.

The first start indexes the library in the background (the header says how
far it has got); you can browse and play while it runs.

To update, copy the new `Apps/TrackerPals` over the old one. Keep its `data`
folder: it holds the database, settings and log. Delete it to start over.

If it doesn't start or misbehaves, `Apps/TrackerPals/data/log.txt` says what
happened. `log.1.txt` to `log.5.txt` are from the sessions before, newest first.

## Buttons

Everywhere: **Select** opens the file manager, **Start** opens Now Playing,
**FN2** opens search, **Menu** asks to quit, Up / Down move, L1 / R1 page through lists.
Except in search, the left stick works like the D-pad and **clicking either
stick** turns the screen off while the music keeps playing; any button wakes it. **Power**
belongs to the firmware and probably puts the whole device to sleep, which
stops the music.
The bottom line lists the main buttons of the current screen.

In the bottom line, a circled letter means press that button; a filled circle means
hold it for half a second. The menus show the same signs beside entries that have a
button of their own.

**File manager**

| Button | Does |
|---|---|
| A | Open the folder, or play the tune (the rest of its folder is queued too) |
| B / Left | Go up a folder (Left also folds subsongs away) |
| Right / Left | Expand or collapse a file's subsongs |
| X | Tick tunes for the queue or a playlist; Y then opens the actions |
| Y | Menu: locate Now Playing (jumps to the file that is playing), hide or unhide the file, search, show, random play, queue, playlists, library and database, settings |
| Select | Change the sort: A-Z, Z-A, recently played, least played |
| L2 | Change what's shown: trackers and chip only (the default), MP3 only, or all |
| R2 | Play everything in the highlighted folder or zip |
| Hold X | The highlighted tune's info and the artist's notes |

**Now Playing**

| Button | Does |
|---|---|
| A / Start | Pause or resume |
| Up / Down | Rate the tune, 1 to 5 stars (the menu clears it) |
| Left / Right | Seek 10 s back or forward (SID tunes can only go back to the start) |
| L1 / R1 | Previous or next tune in the queue |
| L2 / R2 | Previous or next subsong |
| X | Queue |
| Hold X | Artist notes |
| Y | Menu: visualizer, info, artist notes, next channels, add to a playlist, clear the rating, hide, stop random play, stop |
| Hold Y | Next channels, for modules with more than fit |
| B | Back |

**Search** (FN2, or Y in the file manager)

| Button | Does |
|---|---|
| Left stick | Pick a result (left and right, L1 and R1: a page) |
| Press the left stick | Play it, and queue the rest of its folder |
| Right stick or D-pad | Move over the keyboard |
| Press the right stick, or A | Type the key |
| X | Search by track name (also finds named subsongs), artist or file name |
| Y | This folder, or this folder and its subfolders. It starts from the folder open in the file manager |
| B | Delete a letter; with nothing typed, go back |

Every typed word has to match. Search covers indexed files that the Show
setting includes, and lists up to 200.

**Visualizer** (Y in Now Playing)

| Button | Does |
|---|---|
| Left / Right | Previous or next effect |
| Up / Down | Sharper or softer: the effect is drawn at 25, 50 (the default), 75 or 100% of the screen's resolution. Softer is faster |
| X | What stays on screen: the tune and frame rate, only the tune, or nothing |
| A | Pause or resume |
| L1 / R1, L2 / R2 | Previous or next tune, previous or next subsong |
| B / Start | Back to Now Playing |

The screen stays on while the visualizer is open. See
[Visualizer effects](#visualizer-effects) for adding your own.

**Queue:** a folder that was added or played as a whole is one row, such as
"3/24", which Right opens and Left folds up again. A plays from the highlighted
row and X removes it, for a folder with all its tunes. A folder brings in up to
5,000 tunes, subfolders included.

Playing one tune from the file manager queues the other tunes of that folder
around it, in the order shown and without subfolders. Playing a subsong queues
the other subsongs of that file. Playing from the same folder again updates its
row in the queue.

**Hidden files** have a burgundy ∅ in front of a darker name. The queue,
playlists and random play pass over them, and A on one asks whether to unhide
it. Hiding covers all subsongs of the file. Hiding the tune that is playing
moves on to the next one.

**Playlists** starts with three lists that keep themselves up to date: 5 stars,
4 stars, and both.

A green bracket around the progress bar marks the part that repeats, when the
tune loops back to somewhere other than its start.

**Info** (hold X in the file manager, Y in Now Playing) has two pages; Left and Right
switch between them:

- **Info:** title, artist, format, the program it was made with, length, where
  it loops, file size, file date, date added, last played (and the plays before
  that), rating and folder. Date added is when TrackerPals first indexed the
  tune. Tunes indexed before this screen existed have no recorded date, and it
  says so.
- **Artist notes:** the text the artist left in the file, in its own layout.

![Artist notes](docs/screenshots/info-notes.png)
![A folder in the queue](docs/screenshots/queue-folder.png)
![Search](docs/screenshots/search.png)
![Hidden files](docs/screenshots/browser-hidden.png)

| Format | Artist notes | Loop point |
|---|---|---|
| MOD, XM, IT, S3M and other modules | Song message, instrument names, sample names | Yes |
| AHX, HVL | Instrument names | Yes |
| YM | Comment | Yes |
| VGM, VGZ, GYM, some SPC | Comment, ripper | When the file states it |
| NSF, GBS, HES, KSS, SAP, AY | Comment and ripper, when present | From an `.m3u` track list, when it has them |
| SID | Comment, when present | No, the format has no place for it |
| MP3 | ID3 comment | No |

**Looped section plays** (in Settings) is how often a tune's marked loop plays
in all: 1, 2 (the default) or 3 times. It wins over the time limit for tunes
that never end, and over the count in an `.m3u`. Modules, AHX/HVL and YM files
that go back to their very start play once, because that is what those formats
say when no loop was set. A change applies from the next tune.

**Settings** (Y in the browser): the SID engine (reSID fast by default; see
[SID quality](#sid-quality)), tracker interpolation (8-tap sinc
by default), screen-off delay, how long tunes without an end play, and whether Select + Start takes a screenshot.

**Screenshots:** press Select and Start together on any screen. The picture goes to
`data/screenshots/` as a PNG. While this is on (the default), Select and Start do
their own job when you let go of them instead of when you press them.

## Visualizer effects

![Neon Bloom](docs/screenshots/visualizer-bloom.png)
![Channel Orbs](docs/screenshots/visualizer-orbs.png)

Each effect is one text file in the
[Interactive Shader Format](https://docs.isf.video) (ISF): a short JSON header,
then a GLSL shader. To add one, put a `.fs` file in
`Apps/TrackerPals/data/shaders/`, which updates leave alone. A file there with
the same name as a built-in effect replaces it. The built-in ones are in
`Apps/TrackerPals/shaders/`; `Oscilloscope.fs` is commented as a starting point.

Files are read again whenever you switch to an effect. If one has a mistake,
the screen shows the line number. `data/log.txt` has the same message, and the
average frame rate of each effect at each resolution.

What effects get:

| Input | Contents |
|---|---|
| `"TYPE": "audio"` | The waveform now: up to 512 columns, left channel in row 1, right in row 2, 0.5 is silence |
| `"TYPE": "audioFFT"` | The spectrum: up to 512 columns from 0 to 24 kHz, 0 to 1, on a decibel scale with the treble lifted |
| `"NAME": "channels", "TYPE": "image"` | TrackerPals' own addition: one pixel per channel of the tune. Red is its loudness, green its last note from low (0) to high (1). Formats without notes stay at 0.5 |

Several passes, buffers that persist between frames, float buffers, buffer
sizes and `.vs` files work. Values such as `float` and `color` keep their
`DEFAULT`, so change them in the file. Effects that need a picture, a video or
`IMPORTED` files don't run. Shaders must be valid GLSL ES 3.00, which is
stricter than desktop GLSL: write `1.0`, not `1`, for a decimal number.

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

## Bluetooth

Pair and connect the headset or speaker in the stock settings **before**
opening TrackerPals. The app picks its output when it starts, so if you
connect one later, quit and open it again.

## SID quality

The default is the lightest SID engine.
The Brick Pro may manage the accurate ones. In **Settings** (Y in the
browser), pick another SID engine, play a new SID tune, then return to
Settings: the line at the bottom shows the audio load. Under about 50% with
no new late buffers is comfortable.

## Build

Needs Python, `binutils-aarch64-linux-gnu`, CMake and Zig from PyPI:

```sh
pip install ziglang==0.14.1
make -C handheld trimui      # build/TrackerPals-BrickPro.zip
```

Zig targets glibc 2.17, and everything but SDL2 is linked in statically. SDL2
comes from the firmware, because only that build has the TrimUI display
driver. GitHub Actions runs the same steps in `.github/workflows/handheld.yml`.

### Desktop build

To try the UI on a desktop, install `libsdl2-dev`, `libsdl2-ttf-dev`,
`libsqlite3-dev`, `libopenmpt-dev`, `libgme-dev` and `libsidplayfp-dev`, then
run `make -C handheld desktop` (it also builds the HivelyTracker and ST-Sound
replayers for the host). Run it from `handheld/` with
`TP_FONTS=app/TrackerPals/fonts TP_SHADERS=app/TrackerPals/shaders build/trackerpals-desktop ~/Music`. The keyboard
stands in for the buttons: Space is A, Left Ctrl is B, Left Shift is X, Left
Alt is Y, E and T are L1 and R1, Tab and Backspace are L2 and R2, Right Ctrl is
Select, Return is Start and Esc is Menu.

### Fonts

The player uses Iosevka Term 34.10.0 by Renzhi Li, under the
[SIL Open Font License](app/TrackerPals/fonts/LICENSE-Iosevka.txt). The files in
`app/TrackerPals/fonts` are cut down to about 2,600 characters: Latin, Greek,
Cyrillic, the DOS and Windows code pages, arrows and box drawing. To make them
again from the `.ttc` files of an
[Iosevka release](https://github.com/be5invis/Iosevka/releases), run

```sh
pip install fonttools
python handheld/tools/fonts/subset_fonts.py out *.ttc --family "Iosevka Term"
```

then copy the results from `out/subset` as `IosevkaTerm-Regular.ttf`, `-Bold`,
`-Italic` and `-BoldItalic`.

### Screenshots

`python handheld/tools/screenshots.py` regenerates `docs/screenshots/` from a
made-up demo library.

## Porting to other handhelds

The engines, database, library and zip layer, player and screens are plain
C++17. The device-specific parts are `src/audio_out.cpp`, `src/gfx.cpp`,
`src/ui.cpp` and `src/pad.cpp`.

`TP_TRIMUI` turns on the Brick Pro's buttons, backlight and battery. Another
Linux handheld with SDL2 (Knulli, muOS, ROCKNIX) needs its own versions of
those and its own launcher. The 640x480 layout is drawn at the screen's own
resolution.

## How it fits the firmware

- The visualizer opens its own OpenGL ES 3 context (or ES 2) on SDL's window.
- The menu lists folders in `Apps/` that have a `config.json` and runs their
  `launch.sh`.
- Buttons are read from the input device the firmware calls `TRIMUI Player1`.
- CPU and GPU speed: the firmware speeds up only after the player has been busy
  for a while, which can make animations stutter at first. While Now Playing
  moves, the player raises the lowest CPU speed to about 1.2 GHz, and in the
  visualizer to the highest the firmware allows, with the GPU where it can be
  set (`scaling_min_freq`, and `min_freq` under `/sys/class/devfreq`). It puts
  the old values back for music alone, with the screen off, and on exit.
- Screen off sets the brightness to 0 through `/dev/disp` and puts the old
  value back.
- `launch.sh` sets `AUDIODEV=bluealsa` when a Bluetooth output is connected,
  and creates `/tmp/stay_awake` and `/tmp/stay_alive` against the idle timer.

The key codes, brightness calls and Bluetooth route come from open-source
Brick Pro projects: [spruceOS](https://github.com/spruceUI/spruceOS),
[NextUI](https://github.com/LoveRetro/NextUI) and
[Music-Player](https://github.com/nlkcodenew/Music-Player).
