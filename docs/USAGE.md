# Using TrackerPals on the Brick Pro

This guide goes through the screens one by one. The
[handheld README](../handheld/README.md#buttons) lists every button in tables.
The pictures show a made-up demo library.

- [Getting around](#getting-around)
- [File manager](#file-manager)
- [Now Playing](#now-playing)
- [Search](#search)
- [Queue](#queue)
- [Playlists and ratings](#playlists-and-ratings)
- [Hiding tunes](#hiding-tunes)
- [Info and artist notes](#info-and-artist-notes)
- [Visualizer](#visualizer)
- [Settings](#settings)
- [Library and database](#library-and-database)

## Getting around

Five buttons work on every screen:

- **Select (━)** opens the file manager.
- **Start (▶)** opens Now Playing. Hold it to pause or play from any screen.
- **FN1** opens the queue, and closes it. Hold **FN1** for Playlists.
- **FN2** opens search, and closes it.
- **Menu** asks to quit.

The line at the bottom of the screen shows the main buttons of the screen you
are on. A circled letter means press that button. A filled circle means hold it
for half a second. The sticks show as Ⓛ and Ⓡ and the D-pad as a cross, with
the way to push them: ▵╋▽ is the D-pad up or down, ◁Ⓛ▷ the left stick left or
right. **Y** opens a menu with everything else you can do there.

To turn the screen off while the music keeps playing, choose **Screen off** in the
menu of the file manager or Now Playing. The screen also goes off by itself
after two minutes with no button pressed, on any screen and whether or not music
plays, except in the visualizer. Any button turns it back on. [Settings](#settings) can
change the two minutes (from 30 seconds to 10 minutes, or never), and let the shoulder
buttons skip songs while the screen is off.

Press Select and Start together to save a screenshot to
`Apps/TrackerPals/data/screenshots/` on the card. With the setting "Screenshot or
video capture" on Video capture, the same buttons start and stop a video with the
music, saved to `Apps/TrackerPals/data/videos/` (see
[Video capture](../handheld/README.md#video-capture)).

## File manager

![Folders](screenshots/brick-pro/browser-folders.png)

**A** opens a folder and **B** goes back up. The top line shows where you are,
starting from the music folder. **L1** and **R1** move a page at a time. Zip files
open like folders. The ƒ after folder names is a nod to the classic Mac OS and only
appears on the screen: the folders on the card keep their names.

**A** on a tune or subsong plays it and queues the other tunes of its folder. What
was playing before, such as a playlist, goes on where it was once the folder has
ended.

### Files with several tunes

SID, NSF and some other files hold several tunes, called subsongs. The number on
the right says how many. **Right** expands the file and **Left** collapses it.
Each subsong has its own rating and history.

![A SID file with its subsongs](screenshots/brick-pro/browser-subsongs.png)

### Sorting and filtering

**R2** changes the sort: A-Z, Z-A, [A-Z], [Z-A], recently
played, least recently played. The two in brackets group the files by type, then
sort each type by name. The last two show when each file was last played.

![Sorted by most recently played](screenshots/brick-pro/browser-recent.png)

**L2** is the filter: trackers and chip music only (to begin with), MP3 only, or
all files. The top line shows the filter when it is one of the last two.

![The filter set to MP3 only](screenshots/brick-pro/browser-filter.png)

### Ticking several

**X** ticks the highlighted file, subsong or folder. Tick as many as you like,
then press **Y** to play them, play them next, add them to the queue or put them
in a playlist. Once you are ticking, **A** ticks too, and holding **Y** while you
press Up or Down ticks every row on the way. **B** clears the ticks. They go in
the order the file manager shows them, and a folder, or a file with several
subsongs, stays together as one row.

![Ticked files](screenshots/brick-pro/browser-select.png)

### Adding with the left stick

Push the left stick **left** for **Add to playlist**: it lists your playlists,
with **New playlist** at the end, and adds the ticked tunes, or the
highlighted row. Push it **right** for **Add to queue**:

- **Play now** plays them straight away.
- **Play next** puts them right after the tune you hear.
- **Play last** puts them at the end of what is playing now: after the other
  subsongs of the file, or else at the end of its folder or playlist, before
  whatever was queued after that.

![Add to queue](screenshots/brick-pro/add-to-queue.png)

![Add to playlist](screenshots/brick-pro/add-to-playlist.png)

These two menus are the same everywhere: the left stick in the file manager,
search, the queue, playlists and the Playlists screen, and the **Add to
queue...** and **Add to playlist...** entries of the **Y** menus (Now Playing
has them in its menu).

With either menu open, pushing the stick the same way again picks the
highlighted entry, and pushing it the other way closes the menu: in **Add to
playlist** ◁Ⓛ adds and Ⓛ▷ closes, in **Add to queue** Ⓛ▷ adds and ◁Ⓛ closes.
Up and down on the stick move through the entries.

### The menu

![The file manager's menu](screenshots/brick-pro/menu.png)

**Y** opens the menu. When something is playing, **Locate Now Playing** jumps to
its file. **Random play** picks tunes from the highlighted folder, or from the folder
you are in, and repeats nothing until every tune has played once. With the menu open,
**X** goes straight to [Settings](#settings).

Hold **X** on a folder to see what it holds, its subfolders included: files and tunes,
the total length of the tunes that give one, subfolders, hidden files and formats.

## Now Playing

![A module in Now Playing](screenshots/brick-pro/now-playing-mod.png)

From top to bottom: the title, the format, the file name (after the
artist, when the tune names one: "Artist [file name]"), the stars, an
oscilloscope, one lane per channel, and the progress bar.

Modules scroll their patterns, with the playing row highlighted. SID tunes show
the note each voice plays. The coloured bar behind each lane is how loud that
channel is. If a tune has more channels than fit, hold **Y** for the next ones.
Amiga custom formats such as SoundMon or Fred show a level for each side
instead, and most of them play for the time limit in [Settings](#settings) and
fade out, because the files don't say how long they are. SID tunes are the same unless
HVSC's song length list is on the card ([setup](SETUP.md)); without it, a SID tune also
ends after three seconds of quiet.

- **A** or **Start** pauses and resumes.
- **Up** and **Down** change the stars, and wrap around: **Down** on an unrated tune
  gives it 5 stars, **Up** from 5 stars clears the rating.
- **Left** and **Right** go back or forward 10 seconds. SID tunes can only go back
  to the start.
- **L1** and **R1** are the previous and next song. **L2** and **R2** are the previous
  and next subsong, or do the same as **L1** and **R1** for a song without subsongs.
  After 3 seconds of a song, going back first returns to its start.
- **X** opens the artist's notes. Hold **X** for info about the tune, as in the file
  manager.

### Tracker view and scrubber

Modules show every channel up to 16 at once, in pairs: 7 channels get 8 lanes,
with the empty one on the right. When there are more, "(Ch 1-16 / 24)" by the
title says which ones show; the tracker view zooms out to show the rest.

Press the **left stick** for the tracker view, and press it again to leave.
While it is on, the left stick changes the lanes:

- **▵Ⓛ▽** zooms in or out two channels at a time, from 2 lanes up to as many
  as the tune fills (36 at most). Past 16 lanes the notes get smaller, and past
  24 the lanes show only how loud each channel is.
- **◁Ⓛ▷** moves one channel left or right, so 4 lanes go from 1-4 to 2-5.

The top bar shows the number of lanes, such as **8-Ch** (also for 7 channels in
8 lanes): orange while the tracker view is on, and grey once your view differs
from the default, even if you zoomed back to the same number of lanes, since a
zoomed view has the names and traces. Hold the **left stick** in (the info bar shows "Hold 🅛 Reset") to go back
to the view that fits the most channels.

Zoomed in to 8 lanes or fewer, the top two rows of each lane name the channel's
latest instrument, and the bottom two trace how loud it has been lately. The
playing row stays in the middle. A name too long for its lane waits 2.5 seconds,
then scrolls round and round with three spaces between. The engines report how
loud each channel is, not its waveform, so the trace is loudness over time.

![The tracker view](screenshots/brick-pro/now-playing-tracker-view.png)

Press the **right stick** for the scrubber, which works with tracker modules
(MOD, XM, S3M, IT and the like); other formats say so. While it is on:

- **▵Ⓡ▽** steps back or forward one row at a time.
- **◁Ⓡ▷** takes the tempo down or up one BPM at a time.
- Hold the **right stick** in ("Hold 🅡 Reset") to go back to the tune's own speed and leave the scrubber.

The top bar always shows a module's tempo, such as "125 bpm". Once you have
used the scrubber on a tune, it shows the tempo playing and the tune's own, such
as "127/125 bpm", in orange while the scrubber is on and grey once you leave it. Modules can
change their own tempo as they play; your change keeps the same share of it, so
a tune that goes from 125 to 150 BPM after you set 127 goes on at about 152. The
tempo stays until the next tune starts.

![The scrubber](screenshots/brick-pro/now-playing-scrubber.png)

A green bracket under the progress bar marks the part of a tune that repeats. When the
tune plays it again, a bracket above the bar marks each of those times. How often it
repeats is a [setting](#settings). To change it for the tune that is playing, open the
menu with Y and use ◁ ▷ on **Section loops for**: no loop (the loop plays once) up to 5x. A steps to
the next value. The next tune goes by the setting again.

![The menu in Now Playing](screenshots/brick-pro/menu-now-playing.png)

## Search

![Search](screenshots/brick-pro/search.png)

Press **FN2** and type with the right stick: move it over the keys and press it.
The D-pad and **A** work too. **B** deletes a letter. Results appear as you type.

Pick a result with the left stick and press that stick to play it. Push it left
or right to add the result to a playlist or the queue, as in the file manager.
When the menu closes, the highlight is still on that result.

**L1** and **R1** move a page of results, and **L2** and **R2** move the cursor.
Case doesn't matter in search, so instead of shift the keyboard has a **⍰** key:
it stands for one character or none, so "b⍰t" finds bt, bat and bit. Hold **X**
on a result for its info.

The keyboard that asks for a playlist's name is a little different. **L2** and
**R2** move the cursor here too. The key left of Z is shift, and so is **L1**:
press either for one capital, or on the number row one of . , - _ ' " & + ( ).
Hold **A** on the shift key for caps lock (⇪), and press it or **L1** again to
end caps lock. The ␣ key or **R1** types a space.
**Y** saves the name; hold **Y** to give up, after it asks.

![The keyboard, shifted](screenshots/brick-pro/keyboard.png)

- **X** switches between track name, artist and file name. Track name also finds
  named subsongs.
- **Y** switches between this folder and this folder with its subfolders. To
  search everything, open the top folder in the file manager first.

If you type several words, all of them have to match. Search only finds files
that the **L2** filter lets through.

## Queue

![A folder in the queue](screenshots/brick-pro/queue-folder.png)

**FN1** opens the queue from anywhere. Tunes stay in it after they play, and an
arrow marks the current one. The tunes before it are grey.

A folder or a playlist is one row, with [+] in front while folded and [-] while
open: **Right** expands it and **Left** collapses it. Expanding the one that is playing goes straight to the tune
you hear.

**A** plays from the highlighted row. Holding **Y** takes it out of the queue (the file
stays on the card). **Y** opens the queue's menu: **Locate in file manager**, **Hide**,
and **Clear queue**, which asks first; the current tune plays on. In a playlist, **Y**
removes the row and holding **Y** empties the playlist after asking.

Hold **X** on a tune for its info. Push the left stick left or right to add the
row to a playlist or the queue, as in the file manager.

**X** ticks rows, as in the file manager, and once something is ticked **A**
ticks too. Hold **Y** and press Up or Down to tick every row on the way. Then:

- **L2** turns the ticked tunes off: they stay in the queue, grey and in
  italics, but are skipped. **R2** turns them on again. Either ends the ticking.
- **Y** opens the actions: turn off, turn on, remove, add to a playlist or the
  queue, and in a playlist hide or unhide.
- **B** clears the ticks.

![Two tunes ticked, one turned off](screenshots/brick-pro/queue-ticked.png)

Inside an open folder or file, press **R2** to change its order:
Custom (the order it came in), A-Z, Z-A, [A-Z] and [Z-A]. The right stick also
moves up and down.

## Playlists and ratings

![Playlists](screenshots/brick-pro/playlists.png)

Hold **FN1** for **Playlists** from anywhere, or open it from the file manager's menu. The first seven fill themselves:
all tunes with 5 stars, with 4 stars, and with either, then most played,
recently played, never played and played once. Only the last 10 plays of a tune
are kept, so most played counts up to 10.

Press **X** to make a new playlist; it asks for a name. Add tunes with the left
stick in the file manager or search, or tick them, press **Y** and pick **Add to
playlist...**. In Now Playing, the menu has **Add to playlist...** and **Add to
queue...** too. **Y** on a playlist plays it, adds it to the queue or to another
playlist, renames it or deletes it. Deleting a playlist leaves the files alone.

Inside a playlist, the buttons are the same as in the queue: tick, turn tunes
off and on, remove them, and sort a folder with **R2**. A playlist
shows hidden tunes with their ∅, and you can hide or unhide ticked tunes there
through **Y**.

Playing any tune of a playlist puts the whole playlist into the queue, as one row.

Ratings and the last 10 plays belong to the contents of a file, so they survive
renaming and moving it. A play counts after 30 seconds, or at the end of a
shorter tune.

## Hiding tunes

![Hidden files](screenshots/brick-pro/browser-hidden.png)

Choose **Hide** in the menu of the file manager (or **Hide and play next** in Now
Playing) for tunes you never want to hear. They stay in the list with a burgundy
∅, but they never go into the queue, and playlists and random play skip them. Hiding a file hides all its subsongs.

Press **A** on a hidden file to unhide it, or use the menu.

![Unhiding a file](screenshots/brick-pro/unhide.png)

## Info and artist notes

Hold **X** on a file in the file manager, a tune in the queue, a playlist or search, or while a tune plays in Now Playing.
**Left** and **Right**, or **L2** and **R2**, switch between the two pages. **B** goes back, and so does **X**,
pressed or held.

![Info](screenshots/brick-pro/info.png)

Artists often left messages in the names of their samples and instruments. The
second page shows them in their original layout.

![Artist notes](screenshots/brick-pro/info-notes.png)

## Visualizer

![Neon Bloom](screenshots/brick-pro/visualizer-bloom.png)

Open it from the menu in Now Playing (**Y**, then **Y** again). **Left** and **Right** change the effect.
**Up** and **Down** make it sharper or softer; softer runs faster. **X** changes how
much text stays on the screen, and **B** goes back.

![Channel Orbs](screenshots/brick-pro/visualizer-orbs.png)

Nine effects are in the style of old demos: **Copper Bars**, **Plasma**,
**Rotozoomer**, **Checker Tunnel**, **Twister**, **Shade Bobs**, **Sine Scroller**,
**Megademo**, where several of them take turns, and **Greets**, which shows four at
once. The scrollers in the last three show the title and artist, then the artist's
notes and the instrument names. The letters are old demo fonts from
[ianhan/BitmapFonts](https://github.com/ianhan/BitmapFonts), a random one each time.
Effects hold still while there is no music.

![Sine Scroller](screenshots/brick-pro/visualizer-scroller.png)

![Megademo](screenshots/brick-pro/visualizer-megademo.png)

![Greets](screenshots/brick-pro/visualizer-greets.png)

You can [add your own effects](../handheld/README.md#visualizer-effects).

## Settings

![Settings](screenshots/brick-pro/settings.png)

Open **Settings** from the file manager's menu. **Left** and **Right** change the
highlighted setting. Changes to the sound apply from the next tune. The list scrolls;
the audio load stays at the bottom.

- **SID engine:** the default is the lightest. For a more accurate one, watch the
  audio load at the bottom, as described under
  [SID quality](../handheld/README.md#sid-quality).
- **Loopable section repeats:** how often the repeating part of a tune comes round again:
  no loop, or 1x to 5x, as in Now Playing's **Section loops for**.
- **Screen off after idling for:** everywhere but the visualizer.
- **Tunes that never end play for:** the time limit for tunes that give no length.
- **Screenshot or video capture with ━ + ▶:** Off, Screenshot or Video capture.
- **Skip with L1/R1 and L2/R2 while the screen is off:** when on, these buttons
  change the song or subsong and the screen stays off. When off, they turn the
  screen on.
- **Tracker view for the next tune:** "Back to the default" (to begin with)
  starts each tune with the lanes that fit the most channels. "Keep the custom
  view" keeps your zoom from tune to tune.
- **Remember tracker view and scrubber across tunes:** off to begin with, so both
  turn off when a new tune starts. On, they stay on.

## Library and database

![Library and database](screenshots/brick-pro/library.png)

TrackerPals indexes the card in the background when it starts, and the top line
shows how far it has got. If you take files off the card, their ratings and
history are kept in case they come back.

This screen, in the file manager's menu, can scan the card again, move missing
files to an archive, and write lists of your ratings to text files. The
[handheld README](../handheld/README.md#library-and-database) explains each one.
