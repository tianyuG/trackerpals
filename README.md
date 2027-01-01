# TrackerPals

A player for tracker and chip music on the **TrimUI Brick Pro** handheld. It runs
as an app on the stock firmware, so nothing needs flashing.

| File manager | Now Playing |
|---|---|
| ![The file manager on a Brick Pro: folders, file types and star ratings](handheld/docs/screenshots/device-file-manager.png) | ![Now Playing on a Brick Pro: a 16-channel XM module in the tracker view](handheld/docs/screenshots/device-now-playing.png) |

- **Plays files as they are:** modules, Amiga custom formats, C64 SID, console
  and computer chip music, and MP3, also from inside zip files.
- **Now Playing** with scrolling patterns, a level meter per channel, an
  oscilloscope and a mark on the part that loops.
- **Visualizer** with full-screen effects that you can add to.
- **Search** by track name, artist or file name, with an on-screen keyboard.
- **Ratings, play history, playlists, a queue and random play** without repeats.
  Star playlists keep themselves up to date.
- **Hide** tunes you never want to hear, without deleting them.
- **Info and artist notes:** the messages artists left in their files.

## Formats

| Engine | Formats |
|---|---|
| libopenmpt 0.8 | MOD, XM, IT, S3M, MPTM, MTM, MED, OKT, 669, FAR, DBM, AMF, PTM, STM, ULT, DMF and the other libopenmpt formats |
| Game_Music_Emu 0.6.4 | NSF/NSFE, SPC, GBS, VGM/VGZ, GYM, HES, KSS, SAP, AY |
| libsidplayfp 2.16 | SID, PSID, RSID (each subsong is its own entry) |
| HivelyTracker replayer | AHX, HVL |
| ST-Sound | YM (YM2 to YM6) |
| dr_mp3 | MP3 (hidden until the L2 filter allows it) |
| UADE 3.05 | Amiga formats with their own replay routines: SoundMon (BP), Fred, Future Composer (FC3, FC4), Jochen Hippel (HIP, SOG, SOC, HPC), Art of Noise (AON), SidMon (SID1, SID2), Delta Music, Musicline, TFMX, custom players (CUS) and more, by extension or Amiga-style prefix |

## Install

1. Download `TrackerPals-BrickPro.zip` from the newest
   [release](https://github.com/tianyuG/trackerpals/releases) and unzip it.
2. Copy `Apps/TrackerPals` into the `Apps` folder of the SD card.
3. Put music in a `Music` folder at the top of the card. Subfolders and zips are
   fine.
4. Open **Apps → TrackerPals** on the Brick Pro.

[SETUP.md](docs/SETUP.md) walks through it, with updating and Bluetooth. The
[usage guide](docs/USAGE.md) shows every screen in pictures. The
[handheld README](handheld/README.md) has the details: every button and setting,
updating, adding visualizer effects, and Bluetooth.

## Build

Needs Python, `binutils-aarch64-linux-gnu`, CMake and Zig from PyPI:

```sh
pip install ziglang==0.14.1
make -C handheld trimui      # handheld/build/TrackerPals-BrickPro.zip
```

There is also a [desktop build](handheld/README.md#desktop-build) for trying it
with a keyboard.
