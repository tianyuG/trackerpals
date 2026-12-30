# Using TrackerPals on a Raspberry Pi

Everything works by touch. Tap to open or play; flick to scroll. The orange
bar on the right of a list shows where you are, and you can drag it to jump.

## Library

![Library folder view](screenshots/browser-folders.png)

The library opens on **Home**, which lists `~/Music` and any USB drive that is
plugged in. Inside a folder, subfolders come first, then the files the player
understands. Other files are hidden.

- **Format chip:** the coloured label on the right of each file shows its
  format (MOD, XM, SID, NSF and so on).
- **Long names** scroll sideways on their own after a short pause.
- **‹** goes up one folder. **Home** goes back to the list of drives.

### Toolbar

| Button | What it does |
| --- | --- |
| Home | Back to the list of music folders and USB drives |
| A–Z / Z–A / Recent / Least recent | Changes the sort; tap again for the next one. The two "recent" sorts add a column with when each file was last played. |
| Lists | Opens your playlists |
| Random | Plays files at random from this folder and every folder inside it. Nothing repeats until everything has played once, even across a reboot. Tap again (or **Random off** on Now Playing) to stop. |
| Select | Lets you pick several files, subsongs or folders (see below) |

![Sorted by most recently played](screenshots/browser-recent.png)

### Files with several tunes

SID, NSF and some other files hold several tunes (subsongs). Their row shows
how many, for example **4 ▾**. Tap that pill to list the subsongs, and tap a
subsong to play it. Each subsong has its own rating, history and place in
random play.

![Subsongs of a SID file](screenshots/browser-subsongs.png)

### Selecting several

Tap **Select**, tick what you want, then pick an action:

| Button | What it does |
| --- | --- |
| New list | Makes a new playlist (named Playlist 1, 2, ...) from the selection |
| Add to list | Adds the selection to a playlist you pick |
| Play next | Puts the selection straight after the current track in the queue |
| Add to queue | Puts the selection at the end of the queue |
| Cancel | Leaves select mode |

Ticking a folder selects every playable file inside it. Ticking a whole file
with subsongs selects all of its subsongs.

![Select mode](screenshots/browser-select.png)

## Now Playing

![Now Playing a module](screenshots/now-playing-mod.png)

Tapping a file plays it and opens Now Playing. From top to bottom:

- **Title**, and for files with subsongs, **‹ 2/4 ›** to change tune.
- **Format chip**, the author or file name, and **stars**. Tap a star to rate
  1–5; tap the same star again to clear the rating.
- **Oscilloscope** of the whole mix.
- **One lane per channel.** The shaded bar behind each lane is that channel's
  level. Tracker formats (MOD, XM, S3M, IT...) scroll their pattern data, with
  the playing row highlighted. SID files show the note each voice is playing.
  Console formats (NSF, SPC...) show the overall level for now.
- **Progress bar:** tap anywhere on it to jump there.
- **Previous / Play-pause / Next.** Previous restarts the track if it has
  played for more than 3 seconds.
- **Queue** opens the queue. **Channels** appears when a file has more
  channels than fit, and pages through them.

![Now Playing a SID file](screenshots/now-playing-sid.png)

While you browse, a bar at the bottom shows what is playing, with play-pause
and next. Tap it to return to Now Playing.

## Queue

![Queue](screenshots/queue.png)

The queue is a list that stays put: tracks remain after they play, and **▶**
marks the current one. When a track ends, the next one in the queue plays.
Tapping a file in the library plays it at once and adds it just after the
current position. Tap any queue entry to play from there. **Clear** (tap twice
to confirm) empties it.

## Playlists

![Playlists](screenshots/playlists.png)

Open a playlist to see its tracks. Tap a track to play from there, or use
**Play** for the whole list. Both put the tracks into the queue after the
current position. **Add to queue** puts them at the end. **Delete** (tap twice)
removes the playlist but leaves the files alone.

## Ratings and history

Ratings and the last 10 plays are stored per tune. A play counts once a track
has played for 30 seconds (or to the end, if shorter). Both survive renaming
or moving the file, because they are tied to its contents.

## Keyboard (for development)

When run in a window: **Space** play-pause, **Esc** back, **Q** quit.
