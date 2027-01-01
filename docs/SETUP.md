# Setting up TrackerPals on a TrimUI Brick Pro

TrackerPals runs as an app on the Brick Pro's stock firmware, so nothing needs
flashing. This takes you from a download to music playing.

## What you need

- A TrimUI Brick Pro on its stock firmware, with its SD card
- A computer that can read the card
- Music: modules, chip music, SID tunes, MP3s, in folders or zip files

## 1. Get the app

Download `TrackerPals-BrickPro.zip` from the newest
[release](https://github.com/tianyuG/trackerpals/releases) and unzip it. You get
an `Apps/TrackerPals` folder.

## 2. Copy it to the card

1. Turn the Brick Pro off and put its SD card in your computer.
2. Copy `Apps/TrackerPals` into the card's `Apps` folder, so the card has
   `Apps/TrackerPals/launch.sh`.

## 3. Add music

Put music in a `Music` folder at the top of the card. Subfolders and zip files
are fine; TrackerPals opens zips like folders. It reads `Media/Music` too.

Optional extras for SID tunes:

- Copy `Songlengths.md5` from the HVSC `DOCUMENTS` folder into
  `Apps/TrackerPals`, so SID tunes stop at their real length. A copy of HVSC on
  the card works too: the player finds `DOCUMENTS/Songlengths.md5` up to two
  folders inside `Music` (such as `Music/C64Music/DOCUMENTS`). Without it, a SID
  tune ends after three seconds of quiet (sound effects and jingles stop after a
  second or two), or at the time limit in Settings, since SID files don't say
  how long they last.
- Copy the C64 ROMs into `Apps/TrackerPals/roms/` for the few RSID tunes that need them.

## 4. Start it

Put the card back, turn the Brick Pro on and open **Apps → TrackerPals**.

The first start indexes the library in the background; the top bar says how far
it has got. You can browse and play while it runs.

The [usage guide](USAGE.md) shows every screen and button in pictures.

## Bluetooth headphones and speakers

Pair and connect them in the Brick Pro's own settings **before** opening
TrackerPals. The app picks its output when it starts, so if you connect one
later, quit and open it again.

## Updating

Download the new release and copy its `Apps/TrackerPals` over the old one.
Keep the `data` folder inside it: it holds the database (ratings, plays,
playlists, the queue), your settings and the logs. Deleting `data` starts over.

## Troubleshooting

- **It doesn't start, or something misbehaves:** `Apps/TrackerPals/data/log.txt`
  says what happened. `log.1.txt` to `log.5.txt` are from the sessions before,
  newest first. Send the log along with a description of what you did.
- **A file doesn't show up:** the L2 filter in the file manager may hide it
  (MP3s are hidden at first), or it may be hidden with **Hide**. **Rescan the
  library** in **Library and database** (Y in the file manager) looks again.
- **No sound through Bluetooth:** connect the device first, then open the app.

## Building it yourself

See the [handheld README](../handheld/README.md#build). Releases are built by
the same steps on GitHub.
