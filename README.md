# trackerpals

A touch-screen player for tracker and chip music, built for a Raspberry Pi 4
with a small touch screen. It plays files as they are, with no conversion,
by handing each one to the library that knows its format.

| Engine | Formats |
| --- | --- |
| [libopenmpt](https://lib.openmpt.org/libopenmpt/) | MOD, XM, S3M, IT, MPTM, MO3, MED, OKT, 669, MTM, STM, ULT, FAR, PTM, AMS, DBM, DMF, DSM, MDL, PSM, UMX and more |
| [libsidplayfp](https://github.com/libsidplayfp/libsidplayfp) | C64 SID (PSID/RSID) |
| [Game_Music_Emu](https://github.com/libgme/game-music-emu) | NSF/NSFE, SPC, GBS, VGM/VGZ, HES, KSS, AY, SAP, GYM |

Run `python -m trackerpals formats` to see the exact list on your machine.

A native version for the **TrimUI Brick Pro** handheld is in
[handheld/](handheld/README.md). It has its own interface for buttons and
sticks, plays AHX, HVL, YM and MP3 too, and adds search, a visualizer and
artist notes.

| TrimUI Brick Pro: file manager | TrimUI Brick Pro: Now Playing |
| --- | --- |
| ![The file manager on a Brick Pro](handheld/docs/screenshots/device-file-manager.png) | ![Now Playing on a Brick Pro: a 39-channel module](handheld/docs/screenshots/device-now-playing.png) |

The rest of this page is about the Raspberry Pi version.

| Library | Now Playing |
| --- | --- |
| ![Browsing a folder sorted by most recently played](docs/screenshots/browser-recent.png) | ![Now Playing a MOD: oscilloscope, channel meters and scrolling patterns](docs/screenshots/now-playing-mod.png) |
| ![A SID file expanded into its subsongs](docs/screenshots/browser-subsongs.png) | ![Now Playing a SID: one lane of notes per voice](docs/screenshots/now-playing-sid.png) |

More in [docs/USAGE.md](docs/USAGE.md). The screenshots come from
`python tools/screenshots.py`, which builds a made-up demo library.

## What it does

- **Library:** browse `~/Music` and any USB drive. Folders come first, then
  files, each with a format chip. Long names scroll sideways. A scroll bar on
  the right can be dragged.
- **Toolbar:** Home, sort (A–Z, Z–A, recently played, least recently played,
  with a last-played column), playlists, random play over the folder and its
  subfolders, and multi-select.
- **Multi-select:** make a new playlist, add to a playlist, play next, or add
  to the end of the queue. Selecting a folder selects everything in it.
- **Subsongs:** SID, NSF and similar files with several tunes expand into one
  row per tune. Each subsong has its own rating, history and slot in random play.
- **Random play:** no repeats until every tune in the folder tree has played,
  and the progress survives a reboot.
- **Ratings and history:** 1–5 stars (or none) and the last 10 plays per tune,
  kept in SQLite. They are tied to the file's contents, so renaming or moving
  a file keeps them.
- **Now Playing:** title, format, progress (tap to seek), subsong picker,
  stars, an oscilloscope of the mix, and one lane per channel with a level
  meter behind scrolling pattern text (tracker formats) or the notes each
  voice plays (SID).
- **Queue:** a persistent list. Played tracks stay, a marker shows where you
  are, and you clear it yourself.

## Setting up the Pi

The full walkthrough, from a blank SD card to the app starting on boot, is in
[docs/SETUP.md](docs/SETUP.md). The short version:

```
git clone https://github.com/tianyuG/trackerpals ~/trackerpals
cd ~/trackerpals
./deploy/install.sh
```

The installer adds the libraries, builds the small SID shim, makes a Python
environment, mounts USB drives read-only on plug-in, and starts the app on
boot as a user service (`journalctl --user -u trackerpals -f` for logs).
Settings live in `~/.config/trackerpals/config.toml`; see
[deploy/config.example.toml](deploy/config.example.toml).

## Developing on a desktop

```
sudo apt install libopenmpt-dev libgme-dev libsidplayfp-dev libportaudio2 g++ make pkg-config
make -C trackerpals/native
python3 -m venv .venv && .venv/bin/pip install pygame-ce numpy sounddevice pytest
.venv/bin/python -m trackerpals --window          # 800x480 window; --size 1280x720 for others
.venv/bin/python -m pytest
```

The tests build tiny MOD, SID and NSF files themselves and drive the UI on
SDL's dummy video driver, so they need no screen or sound card.

## Layout

```
trackerpals/
  engines/    one adapter per library, behind a common Song interface
  native/     C shim over libsidplayfp's C++ API
  library/    SQLite database, folder scanner, random play
  player.py   queue, transport, play counting, visual snapshots
  audio.py    PortAudio output (reaches PipeWire, so jack/USB/I2S/Bluetooth all work)
  ui/         pygame-ce screens and touch widgets
deploy/       installer, systemd user service, USB automount rule, example config
bringup/      Phase 0 hardware checks
```

## Not done yet

Per-channel oscilloscopes, Furnace (for `.fur` and FamiTracker `.ftm`),
Bluetooth pairing and output switching from the screen, 8BitDo controller
navigation, voice lanes for console formats, and renaming or reordering
playlists.
