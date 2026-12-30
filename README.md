# TrackerPals

A player for tracker and chip music on the **TrimUI Brick Pro** handheld. It runs
as an app on the stock firmware, so nothing needs flashing.

| File manager | Now Playing |
|---|---|
| ![The file manager on a Brick Pro, while the library is indexed](handheld/docs/screenshots/device-file-manager.png) | ![Now Playing on a Brick Pro: a 39-channel module](handheld/docs/screenshots/device-now-playing.png) |

- **Plays files as they are:** modules, C64 SID, console and computer chip
  music, and MP3, also from inside zip files.
- **Now Playing** with scrolling patterns, a level meter per channel, an
  oscilloscope and a mark on the part that loops.
- **Visualizer** with full-screen effects that you can add to.
- **Search** by track name, artist or file name, with an on-screen keyboard.
- **Ratings, play history, playlists, a queue and random play** without repeats.
  Star playlists keep themselves up to date.
- **Hide** tunes you never want to hear, without deleting them.
- **Info and artist notes:** the messages artists left in their files.

| | |
|---|---|
| ![Search](handheld/docs/screenshots/search.png) | ![A folder in the queue](handheld/docs/screenshots/queue-folder.png) |
| ![Visualizer: Neon Bloom](handheld/docs/screenshots/visualizer-bloom.png) | ![Visualizer: Channel Orbs](handheld/docs/screenshots/visualizer-orbs.png) |
| ![Hidden files](handheld/docs/screenshots/browser-hidden.png) | ![Artist notes](handheld/docs/screenshots/info-notes.png) |
| ![The menu in Now Playing](handheld/docs/screenshots/menu-now-playing.png) | ![Playlists](handheld/docs/screenshots/playlists.png) |

## Formats

| Engine | Formats |
|---|---|
| libopenmpt 0.8 | MOD, XM, IT, S3M, MPTM, MTM, MED, OKT, 669, FAR, DBM, AMF, PTM, STM, ULT, DMF and the other libopenmpt formats |
| Game_Music_Emu 0.6.4 | NSF/NSFE, SPC, GBS, VGM/VGZ, GYM, HES, KSS, SAP, AY |
| libsidplayfp 2.16 | SID, PSID, RSID (each subsong is its own entry) |
| HivelyTracker replayer | AHX, HVL |
| ST-Sound | YM (YM2 to YM6) |
| dr_mp3 | MP3 (hidden until the Show setting allows it) |

## Install

1. Build `TrackerPals-BrickPro.zip` (below) and unzip it.
2. Copy `Apps/TrackerPals` into the `Apps` folder of the SD card.
3. Put music in a `Music` folder at the top of the card. Subfolders and zips are
   fine.
4. Open **Apps → TrackerPals** on the Brick Pro.

The [handheld README](handheld/README.md) has the details: every button and
setting, updating, adding visualizer effects, and Bluetooth.

## Build

Needs Python, `binutils-aarch64-linux-gnu`, CMake and Zig from PyPI:

```sh
pip install ziglang==0.14.1
make -C handheld trimui      # handheld/build/TrackerPals-BrickPro.zip
```

There is also a [desktop build](handheld/README.md#desktop-build) for trying it
with a keyboard.
