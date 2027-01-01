# TrackerPals on the TrimUI Brick Pro (stock firmware)

A native C++ player for tracker and chip music, drawn at the Brick Pro's full
1024x768. It runs as an app on the stock firmware, so nothing needs flashing.

| File manager | Now Playing |
|---|---|
| ![The file manager on a Brick Pro: folders, file types and star ratings](docs/screenshots/device-file-manager.png) | ![Now Playing on a Brick Pro: a 16-channel XM module in the tracker view](docs/screenshots/device-now-playing.png) |
| **Tracker view, zoomed to 8 channels** | **Visualizer** |
| ![The tracker view zoomed to 8 lanes, with instrument names and a loudness trace per channel](docs/screenshots/device-tracker-view.png) | ![The visualizer: a plasma with the tune's name in a bitmap-font scroller](docs/screenshots/device-visualizer-scroller.png) |
| **Search** | **Playlists** |
| ![Search, with results above the on-screen keyboard](docs/screenshots/device-search.png) | ![Playlists: star playlists, automatic lists and your own](docs/screenshots/device-playlists.png) |

All were taken on the device, with the player's own [screenshot buttons](#screenshots).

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

Zip files open like folders: the file manager lists what's inside, and the
database keeps each file in a zip as its own entry (for example
`.../collection.zip/Purple Motion/fishy.mod`). A tune is extracted to `/tmp`
when it plays.

Console rips often come with an `.m3u` that names their tracks. Keep it in the
same folder or zip as the music file: TrackerPals then lists only those tracks,
with their names, lengths and loops. An HES or KSS file without one always
shows 256 tracks, because the file can't say which numbers hold music.

UADE plays an Amiga tune by emulating the Amiga and running the format's
original replay routine, in a helper program (`uade/uadecore` in the app
folder). These tunes show the waveform and a level per side, without patterns.
Most of these formats can't say how long they last, so a tune plays for the
time limit in Settings and fades out, unless it ends or falls silent first.
Seeking forward plays the tune ahead without sound, so a long jump takes a
moment; going back starts it again. While UADE tunes play, the helper carries
on from one to the next, and it starts while the tune before a UADE tune plays,
so there is no wait.

VTX and AdLib formats (through AdPlug) are planned. MSX-native formats are not.

## Install

1. Turn the Brick Pro off and put its SD card in your computer.
2. Get `TrackerPals-BrickPro.zip` from the
   [releases](https://github.com/tianyuG/trackerpals/releases), unzip it and copy `Apps/TrackerPals` into the
   card's `Apps` folder, so you have `Apps/TrackerPals/launch.sh`.
3. Put music in a `Music` folder at the top of the card. Subfolders and zips
   are fine. `Media/Music` is read too.
4. Optional: copy `Songlengths.md5` from the HVSC `DOCUMENTS` folder into
   `Apps/TrackerPals`, so SID tunes stop at their real length. A copy of HVSC on
   the card works too: the player finds `DOCUMENTS/Songlengths.md5` up to two
   folders inside `Music` (such as `Music/C64Music/DOCUMENTS`). Without it, a SID
   tune ends after three seconds of quiet (sound effects and jingles stop after a
   second or two), or at the time limit in Settings, since SID files don't say
   how long they last. Copy the C64
   ROMs into `Apps/TrackerPals/roms/` for the few RSID tunes that need them.
5. Put the card back, turn the Brick Pro on and open **Apps → TrackerPals**.

The first start indexes the library in the background (the header says how
far it has got); you can browse and play while it runs.

To update, copy the new `Apps/TrackerPals` over the old one. Keep its `data`
folder: it holds the database, settings and log. Delete it to start over.

If it doesn't start or misbehaves, `Apps/TrackerPals/data/log.txt` says what
happened. `log.1.txt` to `log.5.txt` are from the sessions before, newest first.

## Buttons

For a tour of the screens with pictures, see the [usage guide](../docs/USAGE.md).

These work on every screen:

| Button | Does |
|---|---|
| Select (━) | File manager |
| Start (▶) | Now Playing; hold it to pause or play from any screen (not listed in the info bars) |
| Select + Start | [Screenshot or video capture](#screenshots) |
| FN1 | Queue; hold it for Playlists |
| FN2 | Search |
| Menu | Ask to quit |
| Up / Down, L1 / R1 | Move and page through lists (hold L1 or R1 to keep paging). A held Up or Down stops at the top or bottom; pressing it again there wraps around. Paging never wraps |
| Left stick | Up and down move as the D-pad does (not in Now Playing, where only the D-pad rates). Left and right open the Add to playlist and Add to queue menus in the file manager, search, the queue and playlists; the D-pad does the moving left and right. Now Playing uses the left stick for the tracker view |

FN1 and FN2 also close what they open. Power belongs to the firmware and
probably puts the whole device to sleep, which stops the music.

The bottom line lists the main buttons of the current screen. A circled letter
means press that button, and a filled circle means hold it for half a second.
The sticks show as Ⓛ and Ⓡ with the way to push them (▵Ⓛ▽, ◁Ⓡ▷) and
the D-pad as a cross the same way (▵╋▽ up/down, ◁╋▷ left/right, ╋▷ right).
Every key is in bright white, including written-out ones like L2 and FN2, and
what it does is in grey.
A menu entry that has a button of its own shows the same sign.

**File manager**

| Button | Does |
|---|---|
| A | Open the folder, or play the tune (the rest of its folder is queued too) |
| B | Go up a folder |
| Right / Left | Expand or collapse a file's subsongs. On a folder, open it or go up |
| X | Tick tunes for the queue or a playlist; Y then opens the actions. Once ticking, A ticks too, and holding Y with Up / Down ticks every row on the way |
| Y | Menu: locate Now Playing (jumps to the file that is playing), random play, playlists, hide or unhide the file, screen off, library and database, settings, quit. With the menu open, X opens Settings |
| R2 | Change the sort: A-Z, Z-A, by file type and then name ([A-Z], [Z-A]), recently played, least recently played |
| L2 | Filter: trackers and chip only (the default), MP3 only, or all |
| Hold X | The highlighted tune's info and the artist's notes. On a folder: what it holds, subfolders included (files and tunes, total length of the tunes that give one, subfolders, hidden files, formats) |
| Left stick left | Add to playlist: the ticked tunes, or the highlighted row, to one of your playlists or a new one. In the menu, left again adds to the highlighted playlist and right closes it |
| Left stick right | Add to queue: Play now, Play next (right after the tune playing) or Play last (at the end of what is playing: the other subsongs of its file, or else the rest of its folder or playlist). In the menu, right again runs the highlighted entry and left closes it |

Ticked tunes go into the queue or a playlist in the order the file manager
shows them. A ticked folder, or a file with several subsongs, comes in as one
row that folds open.

**Now Playing**

| Button | Does |
|---|---|
| A / Start | Pause or resume |
| Up / Down | Rate the tune, 1 to 5 stars. It wraps around: down from no rating gives 5 stars, up from 5 clears it. Holding the button stops at the end |
| Left / Right | Seek 10 s back or forward (SID tunes can only go back to the start) |
| L1 / R1 | Previous or next song in the queue, past any other subsongs of this one. L1 goes back to the start first, after 3 seconds of a song |
| L2 / R2 | Previous or next subsong. For a song without subsongs, the same as L1 / R1 |
| X | Artist notes |
| Hold X | Info |
| Y | Menu: visualizer, add to a playlist or the queue, clear the rating, section loops for this tune, hide and play next, screen off, stop random play, stop. With the menu open, Y again opens the visualizer |
| Left stick press | Tracker view on or off (the top bar shows the lanes, such as "8-Ch"). While on, ▵Ⓛ▽ zooms between 2 and 36 lanes, two at a time, and ◁Ⓛ▷ moves one channel left or right; zoomed to 8 lanes or fewer, each lane also names its instrument and traces its loudness; past 16 lanes the notes get smaller, and past 24 the lanes show only how loud each channel is |
| Hold 🅛 (left stick held in) | Back to the view that fits the most channels (up to 16), tracker view off |
| Hold 🅡 (right stick held in) | Back to the tune's own speed, scrubber off |
| Right stick press | Scrubber on or off, for tracker modules. While on, ▵Ⓡ▽ steps one row back or forward and ◁Ⓡ▷ changes the tempo one BPM at a time. The top bar always shows a module's BPM, and "127/125 bpm" (playing/own) once the scrubber has been used on the tune. Holding the stick steps on through the rows: each step plays a moment of its row and then holds there, so holding up goes back through the tune; let go and it plays on. While the scrubber is on, the tracker view leaves out the loudness bars behind the channels and keeps the last rows on screen between steps, so it doesn't flash |
| B | Back |

**Search** (FN2)

| Button | Does |
|---|---|
| Left stick up / down | Pick a result |
| Left stick left / right | Add the result to a playlist, or to the queue (Play now, Play next or Play last) |
| Press the left stick | Play it, and queue the rest of its folder |
| L1 / R1 | A page of results |
| Right stick or D-pad | Move over the keyboard |
| Press the right stick, or A | Type the key |
| L2 / R2 | Move the cursor |
| ⍰ key | One character or none: "b⍰t" finds bt, bat and bit |
| Hold X | The result's info and the artist's notes |
| X | Search by track name (also finds named subsongs), artist or file name |
| Y | This folder, or this folder and its subfolders. It starts from the folder open in the file manager |
| B | Delete a letter; with nothing typed, go back |

Every typed word has to match. Search covers indexed files that the L2
filter includes, and lists up to 200. After an add menu or Info, the highlight
stays on the same result.

The keyboard that asks for a playlist's name has L2 / R2 for the cursor too. Its
shift key (left of Z), or L1, gives one capital, or . , - _ ' " & + ( ) on the
number row; holding A on the shift key is caps lock, and pressing it (or L1)
again ends caps lock. The ␣ key or R1 types a space. The shift key shows ⇧ dim for lower case, ⇧ lit for one capital
and ⇪ for caps lock. Y saves the name; holding Y cancels, after asking.

The battery level in the top bar turns red below 15% and green while charging.

**Visualizer** (Y in Now Playing)

| Button | Does |
|---|---|
| Left / Right | Previous or next effect |
| Up / Down | Sharper or softer: the effect is drawn at 25, 50 (the default), 75 or 100% of the screen's resolution. Softer is faster |
| X | What stays on screen: the tune and frame rate, only the tune, or nothing |
| A | Pause or resume |
| L1 / R1, L2 / R2 | Previous or next song or subsong, as in Now Playing |
| B / Start | Back to Now Playing |

The screen stays on while the visualizer is open. See
[Visualizer effects](#visualizer-effects) for adding your own.

**Queue** (FN1) and a playlist's tunes work the same way:

| Button | Does |
|---|---|
| A | Play from the highlighted row |
| Right / Left | Expand or collapse a folder, playlist or file's subsongs |
| X | Tick the row (for a folded row, all its tunes). Once ticking, A ticks too |
| Hold Y with Up / Down | Once something is ticked: tick every row on the way, as shift and an arrow key do on a computer |
| L2 / R2 | Turn the ticked tunes off or on, and stop ticking. A tune that is off stays in the list, grey, with the name in italics, but is not played. Not ticking, R2 inside an open folder or file changes its order: Custom (the order it came in), A-Z, Z-A, [A-Z], [Z-A] |
| Y | In the queue, a menu: locate in the file manager, hide, clear the queue (it asks first). In a playlist, removes the highlighted row. With tunes ticked: the actions (turn off, turn on, remove, add to a playlist or the queue, and in a playlist hide or unhide) |
| Hold X | The tune's info and the artist's notes; on a folder's group, the folder's info |
| Left stick left / right | Add the ticked tunes, or the row, to a playlist or the queue. In the menu, the same way again runs the highlighted entry, the other way closes it |
| Hold Y | In the queue, remove the highlighted row (from the queue only; the file stays on the card). In a playlist, empty it; it asks first |
| Right stick up / down | Move |
| B | Clear the ticks, or go back |

A folder or playlist that was added or played as a whole is one row, with
[+] in front when it is folded and [-] when it is open, and its count, such as
"3/24". Expanding the one that is playing goes to the tune being played, in the
middle of the screen. Tunes before it are grey. A folder brings in up to 5,000
tunes, subfolders included.

Playing one tune from the file manager queues the other tunes of that folder
around it, in the order shown and without subfolders. Playing a subsong does the
same, starting from that subsong. A folder or playlist that was playing goes on
from its next tune once the new folder has ended, so it can show as two rows.
Playing from the same folder again moves its row to the new place.

**Hidden files** have a burgundy ∅ in front of a darker name. The queue,
playlists and random play pass over them, and A on one asks whether to unhide
it. The queue leaves them out of its list. Hiding covers all subsongs of the file. Hiding the tune that is playing
moves on to the next one.

**Playlists** starts with seven lists that keep themselves up to date: 5 stars,
4 stars, both, most played, recently played, never played (one row per file,
up to 500) and played once. Only the last 10 plays of a tune are kept, so most
played counts up to 10. A playlist shows hidden tunes with their ∅; the queue
never takes them in. X makes a new playlist and asks for its name; Y on a playlist
plays it, adds it to the queue or another playlist, renames it or deletes it.

A green bracket under the progress bar marks the part that repeats. When the tune
plays it again, a bracket above the bar marks each of those times.

**Info** (hold X in the file manager, queue, playlists, search and Now Playing) has two pages; Left and Right (or L2 and R2)
switch between them, and B or X goes back:

- **Info:** title, artist, format, the program it was made with, length, where
  it loops, file size, file date, date added, last played (and the plays before
  that), rating and folder. Date added is when TrackerPals first indexed the
  tune. Tunes indexed before this screen existed have no recorded date, and it
  says so.
- **Artist notes:** the text the artist left in the file, in its own layout.

| Format | Artist notes | Loop point |
|---|---|---|
| MOD, XM, IT, S3M and other modules | Song message, instrument names, sample names | Yes |
| AHX, HVL | Instrument names | Yes |
| YM | Comment | Yes |
| VGM, VGZ, GYM, some SPC | Comment, ripper | When the file states it |
| NSF, GBS, HES, KSS, SAP, AY | Comment and ripper, when present | From an `.m3u` track list, when it has them |
| SID | Comment, when present | No, the format has no place for it |
| MP3 | ID3 comment | No |
| UADE formats | None | No |

**Loopable section repeats** (in Settings) is how often a tune's marked loop plays
in all, shown as how often it comes round again: no loop, 1x (the default,
which plays it twice) up to 5x. It wins over the time limit for tunes
that never end, and over the count in an `.m3u`. Modules, AHX/HVL and YM files
that go back to their very start play once, because that is what those formats
say when no loop was set. A change applies from the next tune.

**Section loops for** in Now Playing's menu (Y) changes it for the tune that is playing,
and only while it plays: the next tune, or going back to this one, goes by the
setting again. It shows `◀ 1x ▶` in place of a button sign. ◁ ▷ on the D-pad
step it from no loop (the loop plays once and the tune ends) to 5x (it comes round
5 more times), stopping at either end; A moves on to the next value and wraps
from 5x to no loop. It's in the menu only when
the tune has a loop that can change.

**Settings** (Y then X in the file manager). The list scrolls, with a scroll bar, and the audio load stays at the bottom:

| Setting | Default |
|---|---|
| SID engine, see [SID quality](#sid-quality) | reSID fast, the lightest |
| Tracker interpolation | 8-tap sinc, the best |
| Screen off after idling for (visualizer bypasses this setting) | 2 minutes, on any screen, music or not; also 30 seconds, 1, 5 or 10 minutes, or never |
| Loopable section repeats | 1x (no loop, 1x to 5x) |
| Tunes that never end play for | 3 minutes |
| Screenshot or video capture with ━ + ▶ | Screenshot |
| Skip with L1/R1 and L2/R2 while the screen is off | Off: they turn the screen on, like any other button |
| Tracker view for the next tune | Back to the default: each tune starts with the lanes that fit the most channels. "Keep the custom view" keeps your zoom and channels |
| Remember tracker view and scrubber across tunes | Off: both turn off when a new tune starts. On: they stay on (the scrubber only for tunes it works with) |

### Screenshots

Press Select and Start together on any screen. The picture goes to
`Apps/TrackerPals/data/screenshots/` as a PNG named by date and time. While the
setting is not Off, Select and Start do their own job when you let go of them
instead of when you press them.

### Video capture

Set "Screenshot or video capture" to Video capture, then press Select and Start
together to start recording and again to stop. A light see-through box in the bottom right corner shows the buttons in black as you press them, in the video too (keys held together get a + between them); it isn't drawn over the visualizer, whose frames come straight from the graphics chip. A red REC mark and the time show
at the top of the screen while it records; the mark is not in the video. The
video goes to `Apps/TrackerPals/data/videos/` as an MKV (Matroska) file named by date and
time: the screen at up to 30 frames a second as JPEG pictures, with the music as
it is heard (48 kHz stereo, uncompressed). Most video players open it, and video
editors take it as it is.

- A busy screen like Now Playing takes about 2 to 3 MB a second, quieter screens
  less. A long recording goes on in a new file every 3.9 GB, roughly 25 minutes
  of Now Playing (the card's file system takes at most 4 GB in one file): the
  next ones end in -2, -3 and so on. Recording stops when the card has less than
  64 MB left, and won't start with less than 256 MB free.
- The pictures are made on a spare processor core. When it can't keep up, the
  video leaves a frame out and players show the one before a little longer, so
  the sound never drifts from the picture.
- The screen doesn't turn itself off while recording, and the processor runs at
  full speed. Turning the screen off with the power button ends the video.
- In the visualizer, each frame is also read back from the graphics chip, which
  can cost the effect some smoothness while recording.

## Visualizer effects

![The Spectrum Flower effect on a Brick Pro](docs/screenshots/device-visualizer-flower.jpg)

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
| `"NAME": "message", "TYPE": "image"` | TrackerPals' own addition: text about the tune for scrollers. It has the title and artist, then the artist's notes and the instrument and sample names, and ends with a gap before it repeats. It is one long line cut into rows that are 48 pixels high and as wide as the picture, first row at y = 0. Alpha is the ink, and the colors are already multiplied by it. `letter()` in `Sine Scroller.fs` reads it |
| `"NAME": "message_colored", "TYPE": "bool"` | TrackerPals' own addition: true when the font of `message` has colors of its own, false when the letters are white for the effect to color |

While there is no sound, `TIME` stands still and `TIMEDELTA` is 0, so effects
hold still. Use those two for movement, not `FRAMEINDEX` or `DATE`.

The text in `message` uses one of twelve bitmap fonts from the demoscene, picked
at random for every tune and every change of effect. They come from
[ianhan/BitmapFonts](https://github.com/ianhan/BitmapFonts); see
[FONTS.md](app/TrackerPals/shaders/FONTS.md). To use your own instead, put them in
`data/shaders/`: `.ttf` and `.otf` files, or pictures of old bitmap fonts that
`tools/fonts/bitmap_fonts.py` has converted to a `.bmp` and a `.txt` file each.
Characters that a font lacks come from bold Iosevka Term. To build a zip that has
more fonts, keep them in a folder of their own outside the repository and add
`SHADER_FONTS=folder` to `make trimui`. Git ignores `.ttf` and `.otf` files next
to the effects, because many licenses don't allow sharing them.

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
card loses nothing. **Library and database** (Y in the file manager) shows the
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

## Sound output

The sound output opens when TrackerPals starts and closes after 10 seconds of
nothing playing (stopped or paused), then opens again with the next tune, which
takes a moment. While it is open and silent, the Brick Pro's headphone and
speaker amplifier picks up faint blips from the board whenever the processor
gets busy (indexing, scrolling, recording); the app itself sends only silence.
It stays open while a video is being recorded.

## SID quality

The default is the lightest SID engine.
The Brick Pro may manage the accurate ones. In **Settings** (Y in the
file manager), pick another SID engine, play a new SID tune, then return to
Settings: the line at the bottom shows the audio load. Under about 50% with
no new late buffers is comfortable.

## Build

Needs Python, `binutils-aarch64-linux-gnu`, CMake and Zig from PyPI:

```sh
pip install ziglang==0.14.1
make -C handheld trimui      # build/TrackerPals-BrickPro.zip
# A release: Actions > release > Run workflow, with a tag such as v2026.12.31.
```

Zig targets glibc 2.17, and everything but SDL2 is linked in statically. SDL2
comes from the firmware, because only that build has the TrimUI display
driver. GitHub Actions runs the same steps in `.github/workflows/handheld.yml`.

### Desktop build

To try the UI on a desktop, install `libsdl2-dev`, `libsdl2-ttf-dev`,
`libsqlite3-dev`, `libopenmpt-dev`, `libgme-dev` and `libsidplayfp-dev`, then
run `make -C handheld desktop` (it also builds the HivelyTracker and ST-Sound
replayers and UADE for the host). Run it from `handheld/` with
`TP_FONTS=app/TrackerPals/fonts TP_SHADERS=app/TrackerPals/shaders build/trackerpals-desktop ~/Music`. The keyboard
stands in for the buttons: Space is A, Left Ctrl is B, Left Shift is X, Left
Alt is Y, E and T are L1 and R1, Tab and Backspace are L2 and R2, Right Ctrl is
Select, Return is Start and Esc is Menu. F1 and F2 are FN1 and FN2, and 8, 2 and
5 on the keypad move and press the left stick.

The checks in `tests/` press buttons in this build: run them with
`python3 handheld/tests/test_search.py` and so on.

### UADE

[UADE](https://zakalwe.fi/uade/) by Heikki Orsila and others is under the GNU
GPL (version 2 or later). Its players in `uade/players` are the original Amiga
replay routines, each under its own author's terms. The build fetches it from
[its GitLab](https://gitlab.com/uade-music-player/uade) together with
bencodetools and libzakalwe.

### Fonts

The player uses Iosevka Term 34.10.0 by Renzhi Li, under the
[SIL Open Font License](app/TrackerPals/fonts/LICENSE-Iosevka.txt). The files in
`app/TrackerPals/fonts` are cut down to about 2,800 characters: Latin, Greek,
Cyrillic, the DOS and Windows code pages, arrows, box drawing and the circled
letters for the buttons. To make them
again from the `.ttc` files of an
[Iosevka release](https://github.com/be5invis/Iosevka/releases), run

```sh
pip install fonttools
python handheld/tools/fonts/subset_fonts.py out *.ttc --family "Iosevka Term"
```

then copy the results from `out/subset` as `IosevkaTerm-Regular.ttf`, `-Bold`,
`-Italic` and `-BoldItalic`.

### Pictures of every screen

`python handheld/tools/screenshots.py` draws each screen from a made-up demo
library into `handheld/build/screenshots/`, for checking a change by eye.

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
  visualizer to the highest the chip is rated for, with the GPU where it can be
  set (`scaling_min_freq` and `scaling_max_freq`, and the same under
  `/sys/class/devfreq`). The firmware can change these at any time, so the
  player checks them every second. The visualizer shows the CPU speed next to the
  frame rate, and `data/log.txt` says when the limits had to be set again. It puts
  the old values back for music alone, with the screen off, and on exit.
- Screen off sets the brightness to 0 through `/dev/disp` and puts the old
  value back.
- `launch.sh` sets `AUDIODEV=bluealsa` when a Bluetooth output is connected,
  and creates `/tmp/stay_awake` and `/tmp/stay_alive` against the idle timer.

The key codes, brightness calls and Bluetooth route come from open-source
Brick Pro projects: [spruceOS](https://github.com/spruceUI/spruceOS),
[NextUI](https://github.com/LoveRetro/NextUI) and
[Music-Player](https://github.com/nlkcodenew/Music-Player).
